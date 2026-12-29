// SPDX-License-Identifier: MIT
#include <nvn2maleoon/state.hpp>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string_view>

namespace {
using namespace nvn2maleoon::api;
using nvn2maleoon::Status;

std::size_t checks{};
std::array<std::string_view, 128> calls{};
std::size_t callCount{};

void check(bool pass, const char* expression, int line) {
    ++checks;
    if (pass) return;
    std::fprintf(stderr, "state.cpp:%d check failed: %s\n", line, expression);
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
    if (actual != NX_MLN_OK || name.substr(0, 3) != "nvn") return;
    for (std::size_t i = 0; i < callCount; ++i) if (calls[i] == name) return;
    CHECK(callCount < calls.size());
    calls[callCount++] = name;
}
#define OK(call) expect((call), NX_MLN_OK, #call, __LINE__)
#define BAD(call) expect((call), NX_MLN_BAD_ARGUMENT, #call, __LINE__)
#define INVALID_STATE(call) expect((call), NX_MLN_BAD_STATE, #call, __LINE__)
#define UNSUPPORTED(call) expect((call), NX_MLN_UNSUPPORTED, #call, __LINE__)

template<class Enum> constexpr Enum invalid() { return static_cast<Enum>(UINT32_MAX); }

void checkRejected(const RasterBindings& binding, Status status = NX_MLN_UNSUPPORTED) {
    NxMlnRasterState out{};
    out.attachments.masked = 11;
    out.attachments.srcColor = NX_FACTOR_DST_ALPHA;
    out.attachments.depth = NX_DEPTH_READ_WRITE;
    out.offsetMask = 3;
    out.cull = 3;
    out.alphaCoverage = 1;
    out.clockwise = 1;
    CHECK(binding.apply(out) == status);
    CHECK(out.attachments.masked == 11 && out.attachments.srcColor == NX_FACTOR_DST_ALPHA);
    CHECK(out.attachments.depth == NX_DEPTH_READ_WRITE && out.cull == 3);
    CHECK(out.offsetMask == 3 && out.alphaCoverage == 1 && out.clockwise == 1);
}

void testBlend() {
    RasterBindings bindings{};
    auto& s = bindings.blend;
    std::uint32_t target{};
    BlendFactor sc{}, dc{}, sa{}, da{};
    BlendEquation rgb{}, alpha{};
    AdvancedMode mode{};
    AdvancedOverlap overlap{};
    bool flag{};

    OK(nvnBlendStateSetBlendTarget(s, 7));
    BAD(nvnBlendStateSetBlendTarget(s, 8));
    OK(nvnBlendStateGetBlendTarget(s, target));
    CHECK(target == 7);
    checkRejected(bindings);
    OK(nvnBlendStateSetBlendTarget(s, 0));
    OK(nvnBlendStateSetBlendFunc(s, BlendFactor::srcAlpha, BlendFactor::invSrcAlpha,
                                 BlendFactor::one, BlendFactor::invDstAlpha));
    BAD(nvnBlendStateSetBlendFunc(s, BlendFactor::zero, BlendFactor::zero,
                                  BlendFactor::zero, invalid<BlendFactor>()));
    OK(nvnBlendStateGetBlendFunc(s, sc, dc, sa, da));
    CHECK(sc == BlendFactor::srcAlpha && dc == BlendFactor::invSrcAlpha);
    CHECK(sa == BlendFactor::one && da == BlendFactor::invDstAlpha);
    OK(nvnBlendStateSetBlendEquation(s, BlendEquation::reverseSubtract, BlendEquation::maximum));
    BAD(nvnBlendStateSetBlendEquation(s, BlendEquation::add, invalid<BlendEquation>()));
    OK(nvnBlendStateGetBlendEquation(s, rgb, alpha));
    CHECK(rgb == BlendEquation::reverseSubtract && alpha == BlendEquation::maximum);

    OK(nvnBlendStateSetAdvancedMode(s, AdvancedMode::multiply));
    BAD(nvnBlendStateSetAdvancedMode(s, invalid<AdvancedMode>()));
    OK(nvnBlendStateGetAdvancedMode(s, mode));
    CHECK(mode == AdvancedMode::multiply);
    checkRejected(bindings);
    OK(nvnBlendStateSetAdvancedMode(s, AdvancedMode::disabled));
    OK(nvnBlendStateSetAdvancedOverlap(s, AdvancedOverlap::conjoint));
    BAD(nvnBlendStateSetAdvancedOverlap(s, invalid<AdvancedOverlap>()));
    OK(nvnBlendStateGetAdvancedOverlap(s, overlap));
    CHECK(overlap == AdvancedOverlap::conjoint);
    checkRejected(bindings);
    OK(nvnBlendStateSetAdvancedOverlap(s, AdvancedOverlap::uncorrelated));
    OK(nvnBlendStateSetAdvancedPremultipliedSrc(s, false));
    OK(nvnBlendStateGetAdvancedPremultipliedSrc(s, flag));
    CHECK(!flag);
    checkRejected(bindings);
    OK(nvnBlendStateSetAdvancedPremultipliedSrc(s, true));
    OK(nvnBlendStateSetAdvancedNormalizedDst(s, false));
    OK(nvnBlendStateGetAdvancedNormalizedDst(s, flag));
    CHECK(!flag);
    checkRejected(bindings);
    OK(nvnBlendStateSetDefaults(s));
    OK(nvnBlendStateGetBlendFunc(s, sc, dc, sa, da));
    CHECK(sc == BlendFactor::one && dc == BlendFactor::zero);
    CHECK(sa == BlendFactor::one && da == BlendFactor::zero);
    OK(nvnBlendStateGetBlendEquation(s, rgb, alpha));
    CHECK(rgb == BlendEquation::add && alpha == BlendEquation::add);
    OK(nvnBlendStateGetAdvancedNormalizedDst(s, flag));
    CHECK(flag);

    NxMlnRasterState out{};
    OK(nvnColorStateSetBlendEnable(bindings.color, 0, true));
    for (std::uint32_t i = 0; i <= NX_FACTOR_INV_CONSTANT_ALPHA; ++i) {
        const auto f = static_cast<BlendFactor>(i);
        OK(nvnBlendStateSetBlendFunc(s, f, f, f, f));
        OK(bindings.apply(out));
        const auto& a = out.attachments;
        CHECK(a.srcColor == i && a.dstColor == i && a.srcAlpha == i && a.dstAlpha == i);
    }
    for (std::uint32_t i = 0; i <= NX_BLEND_REVERSE_SUB; ++i) {
        const auto e = static_cast<BlendEquation>(i);
        OK(nvnBlendStateSetBlendEquation(s, e, e));
        OK(bindings.apply(out));
        CHECK(out.attachments.rgb == i && out.attachments.alpha == i);
    }
    s.srcAlpha = invalid<BlendFactor>();
    checkRejected(bindings, NX_MLN_BAD_ARGUMENT);
    BAD(nvnBlendStateGetBlendFunc(s, sc, dc, sa, da));
    CHECK(sc == BlendFactor::one && da == BlendFactor::zero);
}

void testColorAndChannels() {
    RasterBindings bindings{};
    auto& color = bindings.color;
    auto& masks = bindings.channelMask;
    bool enabled{};
    LogicOp op{};
    CompareFunc test{};
    OK(nvnColorStateSetBlendEnable(color, 7, true));
    BAD(nvnColorStateSetBlendEnable(color, UINT32_MAX, false));
    OK(nvnColorStateGetBlendEnable(color, 7, enabled));
    CHECK(enabled);
    BAD(nvnColorStateGetBlendEnable(color, 8, enabled));
    CHECK(enabled);
    checkRejected(bindings);
    OK(nvnColorStateGetBlendEnable(color, 0, enabled));
    CHECK(!enabled);
    OK(nvnColorStateSetDefaults(color));
    OK(nvnColorStateGetBlendEnable(color, 7, enabled));
    CHECK(!enabled);
    OK(nvnColorStateSetLogicOp(color, LogicOp::xorOp));
    BAD(nvnColorStateSetLogicOp(color, invalid<LogicOp>()));
    OK(nvnColorStateGetLogicOp(color, op));
    CHECK(op == LogicOp::xorOp);
    checkRejected(bindings);
    OK(nvnColorStateSetLogicOp(color, LogicOp::copy));
    OK(nvnColorStateSetAlphaTest(color, CompareFunc::greaterEqual));
    BAD(nvnColorStateSetAlphaTest(color, invalid<CompareFunc>()));
    OK(nvnColorStateGetAlphaTest(color, test));
    CHECK(test == CompareFunc::greaterEqual);
    checkRejected(bindings);
    OK(nvnColorStateSetDefaults(color));
    OK(nvnColorStateGetAlphaTest(color, test));
    CHECK(test == CompareFunc::always);

    bool r{}, g{}, b{}, a{};
    OK(nvnChannelMaskStateSetChannelMask(masks, 3, false, true, false, true));
    BAD(nvnChannelMaskStateSetChannelMask(masks, 8, true, true, true, true));
    OK(nvnChannelMaskStateGetChannelMask(masks, 3, r, g, b, a));
    CHECK(!r && g && !b && a);
    BAD(nvnChannelMaskStateGetChannelMask(masks, UINT32_MAX, r, g, b, a));
    CHECK(!r && g && !b && a);
    checkRejected(bindings);
    OK(nvnChannelMaskStateSetDefaults(masks));
    OK(nvnChannelMaskStateGetChannelMask(masks, 3, r, g, b, a));
    CHECK(r && g && b && a);
    NxMlnRasterState out{};
    for (std::uint32_t bits = 0; bits < 16; ++bits) {
        OK(nvnChannelMaskStateSetChannelMask(masks, 0, (bits & 1) != 0, (bits & 2) != 0,
                                              (bits & 4) != 0, (bits & 8) != 0));
        OK(nvnChannelMaskStateGetChannelMask(masks, 0, r, g, b, a));
        CHECK((unsigned(r) | (unsigned(g) << 1) | (unsigned(b) << 2) | (unsigned(a) << 3)) == bits);
        OK(bindings.apply(out));
        CHECK(out.attachments.masked == (15u ^ bits));
    }
    masks.disabled[1] = 16;
    checkRejected(bindings, NX_MLN_BAD_ARGUMENT);
    BAD(nvnChannelMaskStateGetChannelMask(masks, 1, r, g, b, a));
}
void testDepthStencil() {
    RasterBindings bindings{};
    auto& s = bindings.depthStencil;
    NxMlnRasterState out{};
    bool enabled{};
    CompareFunc compare{};
    StencilOp fail{}, depthFail{}, pass{};
    OK(bindings.apply(out));
    CHECK(out.attachments.depth == NX_DEPTH_DISABLED);
    OK(nvnDepthStencilStateSetDepthWriteEnable(s, true));
    OK(nvnDepthStencilStateGetDepthWriteEnable(s, enabled));
    CHECK(enabled);
    checkRejected(bindings);
    OK(nvnDepthStencilStateSetDepthTestEnable(s, true));
    OK(nvnDepthStencilStateGetDepthTestEnable(s, enabled));
    CHECK(enabled);
    OK(bindings.apply(out));
    CHECK(out.attachments.depth == NX_DEPTH_READ_WRITE);
    OK(nvnDepthStencilStateSetDepthWriteEnable(s, false));
    for (std::uint32_t i = 0; i <= NX_TEST_NEVER; ++i) {
        OK(nvnDepthStencilStateSetDepthFunc(s, static_cast<CompareFunc>(i)));
        BAD(nvnDepthStencilStateSetDepthFunc(s, invalid<CompareFunc>()));
        OK(nvnDepthStencilStateGetDepthFunc(s, compare));
        CHECK(compare == static_cast<CompareFunc>(i));
        OK(bindings.apply(out));
        CHECK(out.attachments.depth == NX_DEPTH_READ && out.attachments.compare == i);
    }
    OK(nvnDepthStencilStateSetStencilTestEnable(s, true));
    OK(nvnDepthStencilStateGetStencilTestEnable(s, enabled));
    CHECK(enabled);
    checkRejected(bindings);
    OK(nvnDepthStencilStateSetStencilTestEnable(s, false));
    OK(nvnDepthStencilStateSetStencilFunc(s, Face::both, CompareFunc::lessEqual));
    OK(nvnDepthStencilStateGetStencilFunc(s, Face::both, compare));
    CHECK(compare == CompareFunc::lessEqual);
    checkRejected(bindings);
    OK(nvnDepthStencilStateSetStencilFunc(s, Face::back, CompareFunc::greater));
    BAD(nvnDepthStencilStateSetStencilFunc(s, Face::none, CompareFunc::never));
    BAD(nvnDepthStencilStateSetStencilFunc(s, Face::both, invalid<CompareFunc>()));
    BAD(nvnDepthStencilStateGetStencilFunc(s, invalid<Face>(), compare));
    INVALID_STATE(nvnDepthStencilStateGetStencilFunc(s, Face::both, compare));
    CHECK(compare == CompareFunc::lessEqual);
    OK(nvnDepthStencilStateGetStencilFunc(s, Face::front, compare));
    CHECK(compare == CompareFunc::lessEqual);
    OK(nvnDepthStencilStateGetStencilFunc(s, Face::back, compare));
    CHECK(compare == CompareFunc::greater);
    OK(nvnDepthStencilStateSetStencilFunc(s, Face::both, CompareFunc::always));

    OK(nvnDepthStencilStateSetStencilOp(s, Face::both, StencilOp::invert,
                                        StencilOp::incrementWrap, StencilOp::replace));
    OK(nvnDepthStencilStateGetStencilOp(s, Face::both, fail, depthFail, pass));
    CHECK(fail == StencilOp::invert && depthFail == StencilOp::incrementWrap && pass == StencilOp::replace);
    checkRejected(bindings);
    OK(nvnDepthStencilStateSetStencilOp(s, Face::front, StencilOp::zero,
                                        StencilOp::decrementClamp, StencilOp::keep));
    BAD(nvnDepthStencilStateSetStencilOp(s, Face::both, StencilOp::zero, StencilOp::zero,
                                         invalid<StencilOp>()));
    BAD(nvnDepthStencilStateSetStencilOp(s, Face::none, StencilOp::zero,
                                         StencilOp::zero, StencilOp::zero));
    BAD(nvnDepthStencilStateGetStencilOp(s, Face::none, fail, depthFail, pass));
    INVALID_STATE(nvnDepthStencilStateGetStencilOp(s, Face::both, fail, depthFail, pass));
    CHECK(fail == StencilOp::invert && depthFail == StencilOp::incrementWrap && pass == StencilOp::replace);
    OK(nvnDepthStencilStateGetStencilOp(s, Face::front, fail, depthFail, pass));
    CHECK(fail == StencilOp::zero && depthFail == StencilOp::decrementClamp && pass == StencilOp::keep);
    OK(nvnDepthStencilStateGetStencilOp(s, Face::back, fail, depthFail, pass));
    CHECK(fail == StencilOp::invert && depthFail == StencilOp::incrementWrap && pass == StencilOp::replace);

    OK(nvnDepthStencilStateSetDefaults(s));
    OK(nvnDepthStencilStateGetStencilOp(s, Face::both, fail, depthFail, pass));
    CHECK(fail == StencilOp::keep && depthFail == StencilOp::keep && pass == StencilOp::keep);
    OK(nvnDepthStencilStateGetDepthTestEnable(s, enabled));
    CHECK(!enabled);
    OK(nvnDepthStencilStateGetDepthFunc(s, compare));
    CHECK(compare == CompareFunc::less);
    OK(bindings.apply(out));
    CHECK(out.attachments.depth == NX_DEPTH_DISABLED);
    s.back.pass = invalid<StencilOp>();
    checkRejected(bindings, NX_MLN_BAD_ARGUMENT);
}

void testPolygon() {
    RasterBindings bindings{};
    auto& s = bindings.polygon;
    NxMlnRasterState out{};
    Face face{};
    FrontFace front{};
    PolygonMode mode{};
    std::uint32_t offset{};
    for (std::uint32_t i = 0; i < 4; ++i) {
        OK(nvnPolygonStateSetCullFace(s, static_cast<Face>(i)));
        BAD(nvnPolygonStateSetCullFace(s, invalid<Face>()));
        OK(nvnPolygonStateGetCullFace(s, face));
        CHECK(face == static_cast<Face>(i));
        OK(bindings.apply(out));
        CHECK(out.cull == i);
    }
    OK(nvnPolygonStateSetFrontFace(s, FrontFace::clockwise));
    BAD(nvnPolygonStateSetFrontFace(s, invalid<FrontFace>()));
    OK(nvnPolygonStateGetFrontFace(s, front));
    CHECK(front == FrontFace::clockwise);
    OK(nvnPolygonStateSetPolygonOffsetEnables(s, 7));
    BAD(nvnPolygonStateSetPolygonOffsetEnables(s, 8));
    OK(nvnPolygonStateGetPolygonOffsetEnables(s, offset));
    CHECK(offset == 7);
    OK(bindings.apply(out));
    CHECK(out.offsetMask == 7 && out.clockwise == 1);
    OK(nvnPolygonStateSetPolygonMode(s, PolygonMode::line));
    BAD(nvnPolygonStateSetPolygonMode(s, invalid<PolygonMode>()));
    OK(nvnPolygonStateGetPolygonMode(s, mode));
    CHECK(mode == PolygonMode::line);
    checkRejected(bindings);
    OK(nvnPolygonStateSetPolygonMode(s, PolygonMode::point));
    checkRejected(bindings);
    OK(nvnPolygonStateSetDefaults(s));
    OK(nvnPolygonStateGetPolygonMode(s, mode));
    CHECK(mode == PolygonMode::fill);
    OK(bindings.apply(out));
    CHECK(out.cull == 0 && out.offsetMask == 0 && out.clockwise == 0);
    s.offsetMask = 16;
    checkRejected(bindings, NX_MLN_BAD_ARGUMENT);
}
void testMultisample() {
    RasterBindings bindings{};
    auto& s = bindings.multisample;
    NxMlnRasterState out{};
    bool flag{};
    std::uint32_t n{}, width{}, height{};
    CoverageModulation mode{};
    OK(nvnMultisampleStateSetAlphaToCoverageEnable(s, true));
    OK(nvnMultisampleStateGetAlphaToCoverageEnable(s, flag));
    CHECK(flag);
    OK(bindings.apply(out));
    CHECK(out.alphaCoverage == 1);
    OK(nvnMultisampleStateSetMultisampleEnable(s, true));
    OK(nvnMultisampleStateGetMultisampleEnable(s, flag));
    CHECK(flag);
    checkRejected(bindings);
    OK(nvnMultisampleStateSetMultisampleEnable(s, false));
    OK(nvnMultisampleStateGetMultisampleEnable(s, flag));
    CHECK(!flag);
    OK(nvnMultisampleStateSetAlphaToCoverageDither(s, true));
    OK(nvnMultisampleStateGetAlphaToCoverageDither(s, flag));
    CHECK(flag);
    checkRejected(bindings);
    OK(nvnMultisampleStateSetAlphaToCoverageDither(s, false));
    OK(nvnMultisampleStateGetAlphaToCoverageDither(s, flag));
    CHECK(!flag);
    OK(nvnMultisampleStateSetCoverageToColorEnable(s, true));
    OK(nvnMultisampleStateGetCoverageToColorEnable(s, flag));
    CHECK(flag);
    checkRejected(bindings);
    OK(nvnMultisampleStateSetCoverageToColorEnable(s, false));
    OK(nvnMultisampleStateGetCoverageToColorEnable(s, flag));
    CHECK(!flag);
    OK(nvnMultisampleStateSetCoverageTruncationEnable(s, true));
    OK(nvnMultisampleStateGetCoverageTruncationEnable(s, flag));
    CHECK(flag);
    checkRejected(bindings);
    OK(nvnMultisampleStateSetCoverageTruncationEnable(s, false));
    OK(nvnMultisampleStateGetCoverageTruncationEnable(s, flag));
    CHECK(!flag);
    OK(nvnMultisampleStateSetSampleLocationsEnable(s, true));
    OK(nvnMultisampleStateGetSampleLocationsEnable(s, flag));
    CHECK(flag);
    checkRejected(bindings);
    OK(nvnMultisampleStateSetSampleLocationsEnable(s, false));
    OK(nvnMultisampleStateGetSampleLocationsEnable(s, flag));
    CHECK(!flag);

    OK(nvnMultisampleStateSetCoverageToColorOutput(s, 7));
    BAD(nvnMultisampleStateSetCoverageToColorOutput(s, 8));
    OK(nvnMultisampleStateGetCoverageToColorOutput(s, n));
    CHECK(n == 7);
    checkRejected(bindings);
    OK(nvnMultisampleStateSetCoverageToColorOutput(s, 0));
    OK(nvnMultisampleStateSetCoverageModulationMode(s, CoverageModulation::rgba));
    BAD(nvnMultisampleStateSetCoverageModulationMode(s, invalid<CoverageModulation>()));
    OK(nvnMultisampleStateGetCoverageModulationMode(s, mode));
    CHECK(mode == CoverageModulation::rgba);
    checkRejected(bindings);
    OK(nvnMultisampleStateSetCoverageModulationMode(s, CoverageModulation::none));
    OK(nvnMultisampleStateGetSampleLocationsGrid(s, width, height));
    CHECK(width == 1 && height == 1);
    OK(nvnMultisampleStateSetSampleLocationsGridEnable(s, true));
    OK(nvnMultisampleStateGetSampleLocationsGridEnable(s, flag));
    CHECK(flag);
    checkRejected(bindings);
    constexpr std::uint32_t widths[]{4, 4, 2, 2, 1};
    constexpr std::uint32_t heights[]{4, 2, 2, 1, 1};
    for (std::uint32_t i = 0; i < 5; ++i) {
        OK(nvnMultisampleStateSetRasterSamples(s, 1u << i));
        OK(nvnMultisampleStateGetSampleLocationsGrid(s, width, height));
        CHECK(width == widths[i] && height == heights[i]);
    }
    OK(nvnMultisampleStateSetSampleLocationsGridEnable(s, false));
    BAD(nvnMultisampleStateSetRasterSamples(s, 0));
    BAD(nvnMultisampleStateSetRasterSamples(s, 3));
    BAD(nvnMultisampleStateSetRasterSamples(s, 32));
    OK(nvnMultisampleStateGetRasterSamples(s, n));
    CHECK(n == 16);
    checkRejected(bindings);
    OK(nvnMultisampleStateSetRasterSamples(s, 1));
    OK(nvnMultisampleStateSetSamples(s, 4));
    BAD(nvnMultisampleStateSetSamples(s, 0));
    BAD(nvnMultisampleStateSetSamples(s, 6));
    BAD(nvnMultisampleStateSetSamples(s, UINT32_MAX));
    OK(nvnMultisampleStateGetSamples(s, n));
    CHECK(n == 4);
    checkRejected(bindings);
    OK(nvnMultisampleStateSetDefaults(s));
    OK(nvnMultisampleStateGetSamples(s, n));
    CHECK(n == 1);
    OK(bindings.apply(out));
    CHECK(out.alphaCoverage == 0);

    SampleLocations input{}, result{};
    input[0] = {0.0f, 0.25f};
    input[1] = {0.75f, 0.125f};
    OK(nvnMultisampleStateSetSampleLocations(s, 14, 2, input));
    input[0] = {0.375f, 0.125f};
    input[1].x = std::numeric_limits<float>::quiet_NaN();
    BAD(nvnMultisampleStateSetSampleLocations(s, 14, 2, input));
    input[1].x = 1;
    BAD(nvnMultisampleStateSetSampleLocations(s, 14, 2, input));
    input[1].x = -0.5f;
    BAD(nvnMultisampleStateSetSampleLocations(s, 14, 2, input));
    input[1].x = 0;
    input[1].y = std::numeric_limits<float>::infinity();
    BAD(nvnMultisampleStateSetSampleLocations(s, 14, 2, input));
    input[1].y = 0;
    BAD(nvnMultisampleStateSetSampleLocations(s, 15, 2, input));
    BAD(nvnMultisampleStateSetSampleLocations(s, SIZE_MAX, 1, input));
    BAD(nvnMultisampleStateSetSampleLocations(s, 1, SIZE_MAX, input));
    BAD(nvnMultisampleStateSetSampleLocations(s, 0, 0, input));
    result[2] = {0.25f, 0.25f};
    OK(nvnMultisampleStateGetSampleLocations(s, 14, 2, result));
    CHECK(result[0].x == 0 && result[0].y == 0.25f);
    CHECK(result[1].x == 0.75f && result[1].y == 0.125f);
    CHECK(result[2].x == 0.25f && result[2].y == 0.25f);
    BAD(nvnMultisampleStateGetSampleLocations(s, 15, 2, result));
    BAD(nvnMultisampleStateGetSampleLocations(s, SIZE_MAX, SIZE_MAX, result));
    CHECK(result[0].x == 0 && result[1].x == 0.75f);
    checkRejected(bindings);
    OK(nvnMultisampleStateSetDefaults(s));
    OK(nvnMultisampleStateGetSampleLocations(s, 0, sampleLocationCount, result));
    for (const auto& point : result) CHECK(point.x == 0.5f && point.y == 0.5f);
    OK(bindings.apply(out));
    s.rasterSamples = 0;
    BAD(nvnMultisampleStateGetSampleLocationsGrid(s, width, height));
    checkRejected(bindings, NX_MLN_BAD_ARGUMENT);
    s.rasterSamples = 1;
    s.locations[2].x = 1;
    BAD(nvnMultisampleStateGetSampleLocations(s, 0, 3, result));
    checkRejected(bindings, NX_MLN_BAD_ARGUMENT);
}
void testVertices() {
    VertexBindings binding{};
    auto& attr = binding.attributes[15];
    auto& step = binding.streams[12];
    NxMlnVertexLayout layout{};
    VertexFormat format{};
    std::uint32_t n{};
    OK(binding.apply(layout));
    CHECK(layout.attributes == 0 && layout.streams == 0);
    OK(nvnVertexAttribStateSetStreamIndex(attr, 12));
    BAD(nvnVertexAttribStateSetStreamIndex(attr, NX_MLN_VERTEX_SLOTS));
    OK(nvnVertexAttribStateGetStreamIndex(attr, n));
    CHECK(n == 12);
    INVALID_STATE(binding.apply(layout));
    OK(nvnVertexAttribStateSetFormat(attr, VertexFormat::float3, 4));
    BAD(nvnVertexAttribStateSetFormat(attr, VertexFormat::float4, 2));
    BAD(nvnVertexAttribStateSetFormat(attr, VertexFormat::half2, 3));
    BAD(nvnVertexAttribStateSetFormat(attr, VertexFormat::disabled, 1));
    BAD(nvnVertexAttribStateSetFormat(attr, VertexFormat::rgba8Unorm, UINT64_MAX));
    BAD(nvnVertexAttribStateSetFormat(attr, invalid<VertexFormat>(), 0));
    OK(nvnVertexAttribStateGetFormat(attr, format, n));
    CHECK(format == VertexFormat::float3 && n == 4);
    OK(nvnVertexStreamStateSetStride(step, 16));
    BAD(nvnVertexStreamStateSetStride(step, std::uint64_t{1} << 32));
    OK(nvnVertexStreamStateGetStride(step, n));
    CHECK(n == 16);
    OK(nvnVertexStreamStateSetDivisor(step, 3));
    BAD(nvnVertexStreamStateSetDivisor(step, UINT64_MAX));
    OK(nvnVertexStreamStateGetDivisor(step, n));
    CHECK(n == 3);
    OK(nvnVertexAttribStateSetFormat(binding.attributes[2], VertexFormat::rgba8Unorm, 1));
    OK(nvnVertexStreamStateSetStride(binding.streams[0], 5));
    OK(nvnVertexAttribStateSetFormat(binding.attributes[5], VertexFormat::half2, 0));
    OK(nvnVertexAttribStateSetStreamIndex(binding.attributes[5], 12));
    OK(binding.apply(layout));
    CHECK(layout.attributes == ((1u << 15) | (1u << 5) | (1u << 2)));
    CHECK(layout.streams == ((1u << 12) | 1u));
    CHECK(layout.attribute[15].stream == 12 && layout.attribute[15].offset == 4);
    CHECK(layout.attribute[15].format == NX_MLN_FLOAT3 && layout.attribute[5].format == NX_MLN_HALF2);
    CHECK(layout.attribute[2].format == NX_MLN_RGBA8_UNORM && layout.attribute[2].offset == 1);
    CHECK(layout.step[12].stride == 16 && layout.step[12].divisor == 3 && layout.step[0].stride == 5);
    OK(nvnVertexStreamStateSetStride(step, 14));
    UNSUPPORTED(binding.apply(layout));
    CHECK(layout.step[12].stride == 16 && layout.attribute[15].format == NX_MLN_FLOAT3);
    OK(nvnVertexStreamStateSetStride(step, 0));
    OK(binding.apply(layout));
    CHECK(layout.step[12].stride == 0 && layout.step[12].divisor == 3);
    OK(nvnVertexStreamStateSetDefaults(step));
    OK(nvnVertexStreamStateGetDivisor(step, n));
    CHECK(n == 0);
    OK(nvnVertexAttribStateSetDefaults(attr));
    OK(nvnVertexAttribStateGetFormat(attr, format, n));
    CHECK(format == VertexFormat::disabled && n == 0);
    OK(nvnVertexAttribStateGetStreamIndex(attr, n));
    CHECK(n == 0);
    OK(binding.apply(layout));
    CHECK(layout.attributes == ((1u << 5) | (1u << 2)));
    CHECK(layout.attribute[15].format == 0 && layout.step[12].divisor == 0);
    OK(nvnVertexStreamStateSetDivisor(binding.streams[1], 1));
    INVALID_STATE(binding.apply(layout));
    CHECK(layout.streams == ((1u << 12) | 1u));
    binding = {};
    binding.attributes[0].stream = UINT32_MAX;
    BAD(binding.apply(layout));
    BAD(nvnVertexAttribStateGetStreamIndex(binding.attributes[0], n));
    binding = {};
    binding.attributes[0].format = invalid<VertexFormat>();
    BAD(binding.apply(layout));
    BAD(nvnVertexAttribStateGetFormat(binding.attributes[0], format, n));
    binding = {};
    for (std::uint32_t i = NX_MLN_FLOAT2; i <= NX_MLN_HALF2; ++i) {
        OK(nvnVertexAttribStateSetFormat(binding.attributes[0], static_cast<VertexFormat>(i), 0));
        OK(binding.apply(layout));
        CHECK(layout.attributes == 1 && layout.streams == 1 && layout.attribute[0].format == i);
    }
}

void testMerge() {
    RasterBindings binding{};
    NxMlnRasterState out{};
    out.factor = 2.0f;
    out.units = -0.25f;
    out.clamp = 0.5f;
    out.blend[2] = 0.25f;
    out.depthClamp = 1;
    out.topology = NX_MLN_TRIANGLE_STRIP;
    out.area.flags = NX_MLN_VIEWPORT | NX_MLN_DEPTH_RANGE | NX_MLN_SCISSOR;
    out.area.viewport[2] = 800;
    out.area.viewport[3] = 600;
    out.area.scissor[2] = 400;
    out.area.scissor[3] = 300;
    out.area.depth[1] = 1;
    OK(nvnBlendStateSetBlendFunc(binding.blend, BlendFactor::srcAlpha, BlendFactor::invSrcAlpha,
                                 BlendFactor::one, BlendFactor::zero));
    OK(nvnBlendStateSetBlendEquation(binding.blend, BlendEquation::subtract, BlendEquation::add));
    OK(nvnColorStateSetBlendEnable(binding.color, 0, true));
    OK(nvnChannelMaskStateSetChannelMask(binding.channelMask, 0, false, true, true, false));
    OK(nvnDepthStencilStateSetDepthTestEnable(binding.depthStencil, true));
    OK(nvnDepthStencilStateSetDepthFunc(binding.depthStencil, CompareFunc::greaterEqual));
    OK(nvnPolygonStateSetCullFace(binding.polygon, Face::back));
    OK(nvnPolygonStateSetFrontFace(binding.polygon, FrontFace::clockwise));
    OK(nvnPolygonStateSetPolygonOffsetEnables(binding.polygon, 4));
    OK(nvnMultisampleStateSetAlphaToCoverageEnable(binding.multisample, true));
    OK(binding.apply(out));
    CHECK(out.factor == 2 && out.units == -0.25f && out.clamp == 0.5f && out.blend[2] == 0.25f);
    CHECK(out.depthClamp == 1 && out.topology == NX_MLN_TRIANGLE_STRIP);
    CHECK(out.area.viewport[2] == 800 && out.area.scissor[3] == 300 && out.area.depth[1] == 1);
    CHECK(out.cull == 2 && out.clockwise == 1 && out.offsetMask == 4 && out.alphaCoverage == 1);
    const auto& a = out.attachments;
    CHECK(a.enabled == 1 && a.masked == 9 && a.rgb == NX_BLEND_SUB && a.alpha == NX_BLEND_ADD);
    CHECK(a.srcColor == NX_FACTOR_SRC_ALPHA && a.dstColor == NX_FACTOR_INV_SRC_ALPHA);
    CHECK(a.srcAlpha == NX_FACTOR_ONE && a.dstAlpha == NX_FACTOR_ZERO);
    CHECK(a.depth == NX_DEPTH_READ && a.compare == NX_TEST_GEQUAL);

    binding = {};
    out.area.viewport[3] = 0;
    BAD(binding.apply(out));
    out.area.viewport[3] = 600;
    out.area.depth[0] = std::numeric_limits<float>::quiet_NaN();
    BAD(binding.apply(out));
    out.area.depth[0] = 0;
    out.area.scissor[2] = -1;
    BAD(binding.apply(out));
    out.area.flags = 16;
    BAD(binding.apply(out));
    out.area = {};
    out.topology = UINT32_MAX;
    BAD(binding.apply(out));
    out.topology = NX_MLN_POINTS;
    out.depthClamp = 2;
    BAD(binding.apply(out));
    out.depthClamp = 0;
    out.factor = std::numeric_limits<float>::infinity();
    BAD(binding.apply(out));
    out.factor = 0;
    out.blend[3] = std::numeric_limits<float>::quiet_NaN();
    BAD(binding.apply(out));
    CHECK(out.cull == 2 && a.enabled == 1 && a.masked == 9);
    out.blend[3] = 0;
    OK(binding.apply(out));
    CHECK(out.cull == 0 && a.enabled == 0 && a.masked == 0 && out.topology == NX_MLN_POINTS);
}

} // namespace
int main(int argc, char** argv) {
    testBlend();
    testColorAndChannels();
    testDepthStencil();
    testPolygon();
    testMultisample();
    testVertices();
    testMerge();
    CHECK(callCount == 83);
    if (argc > 1 && std::string_view(argv[1]) == "--list") {
        for (std::size_t i = 0; i < callCount; ++i)
            std::printf("%.*s\n", static_cast<int>(calls[i].size()), calls[i].data());
    } else {
        std::printf("state: %zu checks passed, %zu distinct nvn functions succeeded\n", checks, callCount);
    }
    return EXIT_SUCCESS;
}
