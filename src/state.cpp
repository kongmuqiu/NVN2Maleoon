// SPDX-License-Identifier: MIT
#include <nvn2maleoon/state.hpp>
#include <cmath>

namespace nvn2maleoon::api {
namespace {
bool validFactors(BlendFactor srcColor, BlendFactor dstColor, BlendFactor srcAlpha,
                  BlendFactor dstAlpha) noexcept {
    constexpr auto last = BlendFactor::invConstantAlpha;
    return srcColor <= last && dstColor <= last && srcAlpha <= last && dstAlpha <= last;
}
bool validEquations(BlendEquation rgb, BlendEquation alpha) noexcept {
    return rgb <= BlendEquation::reverseSubtract && alpha <= BlendEquation::reverseSubtract;
}
bool validStencilFace(Face face) noexcept {
    return face >= Face::front && face <= Face::both;
}
bool validOps(StencilOp fail, StencilOp depthFail, StencilOp pass) noexcept {
    constexpr auto last = StencilOp::decrementWrap;
    return fail <= last && depthFail <= last && pass <= last;
}
bool validStencil(const StencilFaceState& face) noexcept {
    return face.func <= CompareFunc::never && validOps(face.fail, face.depthFail, face.pass);
}
bool sameOps(const StencilFaceState& a, const StencilFaceState& b) noexcept {
    return a.fail == b.fail && a.depthFail == b.depthFail && a.pass == b.pass;
}
bool defaultStencil(const StencilFaceState& face) noexcept {
    return face.func == CompareFunc::always && sameOps(face, StencilFaceState{});
}
bool validSamples(std::uint32_t n) noexcept {
    return n == 1 || n == 2 || n == 4 || n == 8 || n == 16;
}
bool validRange(std::size_t first, std::size_t count) noexcept {
    return first < sampleLocationCount && count && count <= sampleLocationCount - first;
}
bool validLocation(SampleLocation p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) &&
           p.x >= 0 && p.x < 1 && p.y >= 0 && p.y < 1;
}
std::uint32_t vertexAlignment(VertexFormat format) noexcept {
    switch (format) {
    case VertexFormat::float2:
    case VertexFormat::float3:
    case VertexFormat::float4: return 4;
    case VertexFormat::half2: return 2;
    case VertexFormat::rgba8Unorm: return 1;
    default: return 0;
    }
}
bool validFormat(VertexFormat format, std::uint64_t offset) noexcept {
    if (format == VertexFormat::disabled) return offset == 0;
    const auto alignment = vertexAlignment(format);
    return alignment && offset <= UINT32_MAX && offset % alignment == 0;
}
} // namespace

Status nvnBlendStateSetDefaults(BlendState& state) noexcept {
    state = {};
    return NX_MLN_OK;
}
Status nvnBlendStateSetBlendTarget(BlendState& state, std::uint32_t value) noexcept {
    if (!(value < colorTargetCount)) return NX_MLN_BAD_ARGUMENT;
    state.target = value;
    return NX_MLN_OK;
}
Status nvnBlendStateGetBlendTarget(const BlendState& state, std::uint32_t& out) noexcept {
    const auto value = state.target;
    if (!(value < colorTargetCount)) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnBlendStateSetAdvancedMode(BlendState& state, AdvancedMode value) noexcept {
    if (!(value <= AdvancedMode::luminosity)) return NX_MLN_BAD_ARGUMENT;
    state.mode = value;
    return NX_MLN_OK;
}
Status nvnBlendStateGetAdvancedMode(const BlendState& state, AdvancedMode& out) noexcept {
    const auto value = state.mode;
    if (!(value <= AdvancedMode::luminosity)) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnBlendStateSetAdvancedOverlap(BlendState& state, AdvancedOverlap value) noexcept {
    if (!(value <= AdvancedOverlap::conjoint)) return NX_MLN_BAD_ARGUMENT;
    state.overlap = value;
    return NX_MLN_OK;
}
Status nvnBlendStateGetAdvancedOverlap(const BlendState& state, AdvancedOverlap& out) noexcept {
    const auto value = state.overlap;
    if (!(value <= AdvancedOverlap::conjoint)) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnBlendStateSetAdvancedPremultipliedSrc(BlendState& state, bool value) noexcept {
    state.premultipliedSrc = value;
    return NX_MLN_OK;
}
Status nvnBlendStateGetAdvancedPremultipliedSrc(const BlendState& state, bool& out) noexcept {
    out = state.premultipliedSrc;
    return NX_MLN_OK;
}
Status nvnBlendStateSetAdvancedNormalizedDst(BlendState& state, bool value) noexcept {
    state.normalizedDst = value;
    return NX_MLN_OK;
}
Status nvnBlendStateGetAdvancedNormalizedDst(const BlendState& state, bool& out) noexcept {
    out = state.normalizedDst;
    return NX_MLN_OK;
}
Status nvnBlendStateSetBlendFunc(BlendState& s, BlendFactor srcColor, BlendFactor dstColor,
                                BlendFactor srcAlpha, BlendFactor dstAlpha) noexcept {
    if (!validFactors(srcColor, dstColor, srcAlpha, dstAlpha)) return NX_MLN_BAD_ARGUMENT;
    s.srcColor = srcColor;
    s.dstColor = dstColor;
    s.srcAlpha = srcAlpha;
    s.dstAlpha = dstAlpha;
    return NX_MLN_OK;
}
Status nvnBlendStateGetBlendFunc(const BlendState& s, BlendFactor& srcColor, BlendFactor& dstColor,
                                BlendFactor& srcAlpha, BlendFactor& dstAlpha) noexcept {
    if (!validFactors(s.srcColor, s.dstColor, s.srcAlpha, s.dstAlpha)) return NX_MLN_BAD_ARGUMENT;
    srcColor = s.srcColor;
    dstColor = s.dstColor;
    srcAlpha = s.srcAlpha;
    dstAlpha = s.dstAlpha;
    return NX_MLN_OK;
}
Status nvnBlendStateSetBlendEquation(BlendState& s, BlendEquation rgb, BlendEquation alpha) noexcept {
    if (!validEquations(rgb, alpha)) return NX_MLN_BAD_ARGUMENT;
    s.rgb = rgb;
    s.alpha = alpha;
    return NX_MLN_OK;
}
Status nvnBlendStateGetBlendEquation(const BlendState& s, BlendEquation& rgb,
                                    BlendEquation& alpha) noexcept {
    if (!validEquations(s.rgb, s.alpha)) return NX_MLN_BAD_ARGUMENT;
    rgb = s.rgb;
    alpha = s.alpha;
    return NX_MLN_OK;
}

Status nvnColorStateSetDefaults(ColorState& state) noexcept {
    state = {};
    return NX_MLN_OK;
}
Status nvnColorStateSetLogicOp(ColorState& state, LogicOp value) noexcept {
    if (!(value <= LogicOp::set)) return NX_MLN_BAD_ARGUMENT;
    state.logic = value;
    return NX_MLN_OK;
}
Status nvnColorStateGetLogicOp(const ColorState& state, LogicOp& out) noexcept {
    const auto value = state.logic;
    if (!(value <= LogicOp::set)) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnColorStateSetAlphaTest(ColorState& state, CompareFunc value) noexcept {
    if (!(value <= CompareFunc::never)) return NX_MLN_BAD_ARGUMENT;
    state.alphaTest = value;
    return NX_MLN_OK;
}
Status nvnColorStateGetAlphaTest(const ColorState& state, CompareFunc& out) noexcept {
    const auto value = state.alphaTest;
    if (!(value <= CompareFunc::never)) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnColorStateSetBlendEnable(ColorState& s, std::uint32_t target, bool enabled) noexcept {
    if (target >= colorTargetCount) return NX_MLN_BAD_ARGUMENT;
    s.blendEnabled[target] = enabled;
    return NX_MLN_OK;
}
Status nvnColorStateGetBlendEnable(const ColorState& s, std::uint32_t target, bool& enabled) noexcept {
    if (target >= colorTargetCount) return NX_MLN_BAD_ARGUMENT;
    enabled = s.blendEnabled[target];
    return NX_MLN_OK;
}

Status nvnChannelMaskStateSetDefaults(ChannelMaskState& state) noexcept {
    state = {};
    return NX_MLN_OK;
}
Status nvnChannelMaskStateSetChannelMask(ChannelMaskState& s, std::uint32_t target,
                                         bool r, bool g, bool b, bool a) noexcept {
    if (target >= colorTargetCount) return NX_MLN_BAD_ARGUMENT;
    s.disabled[target] = (r ? 0u : 1u) | (g ? 0u : 2u) | (b ? 0u : 4u) | (a ? 0u : 8u);
    return NX_MLN_OK;
}
Status nvnChannelMaskStateGetChannelMask(const ChannelMaskState& s, std::uint32_t target,
                                         bool& r, bool& g, bool& b, bool& a) noexcept {
    if (target >= colorTargetCount || s.disabled[target] > 15) return NX_MLN_BAD_ARGUMENT;
    const auto mask = s.disabled[target];
    r = !(mask & 1u);
    g = !(mask & 2u);
    b = !(mask & 4u);
    a = !(mask & 8u);
    return NX_MLN_OK;
}

Status nvnDepthStencilStateSetDefaults(DepthStencilState& state) noexcept {
    state = {};
    return NX_MLN_OK;
}
Status nvnDepthStencilStateSetDepthTestEnable(DepthStencilState& state, bool value) noexcept {
    state.depthTest = value;
    return NX_MLN_OK;
}
Status nvnDepthStencilStateGetDepthTestEnable(const DepthStencilState& state, bool& out) noexcept {
    out = state.depthTest;
    return NX_MLN_OK;
}
Status nvnDepthStencilStateSetDepthWriteEnable(DepthStencilState& state, bool value) noexcept {
    state.depthWrite = value;
    return NX_MLN_OK;
}
Status nvnDepthStencilStateGetDepthWriteEnable(const DepthStencilState& state, bool& out) noexcept {
    out = state.depthWrite;
    return NX_MLN_OK;
}
Status nvnDepthStencilStateSetDepthFunc(DepthStencilState& state, CompareFunc value) noexcept {
    if (!(value <= CompareFunc::never)) return NX_MLN_BAD_ARGUMENT;
    state.depthFunc = value;
    return NX_MLN_OK;
}
Status nvnDepthStencilStateGetDepthFunc(const DepthStencilState& state, CompareFunc& out) noexcept {
    const auto value = state.depthFunc;
    if (!(value <= CompareFunc::never)) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnDepthStencilStateSetStencilTestEnable(DepthStencilState& state, bool value) noexcept {
    state.stencilTest = value;
    return NX_MLN_OK;
}
Status nvnDepthStencilStateGetStencilTestEnable(const DepthStencilState& state, bool& out) noexcept {
    out = state.stencilTest;
    return NX_MLN_OK;
}
Status nvnDepthStencilStateSetStencilFunc(DepthStencilState& s, Face face, CompareFunc func) noexcept {
    if (!validStencilFace(face) || func > CompareFunc::never) return NX_MLN_BAD_ARGUMENT;
    if (face != Face::back) s.front.func = func;
    if (face != Face::front) s.back.func = func;
    return NX_MLN_OK;
}
Status nvnDepthStencilStateGetStencilFunc(const DepthStencilState& s, Face face, CompareFunc& func) noexcept {
    if (!validStencilFace(face)) return NX_MLN_BAD_ARGUMENT;
    const auto value = face == Face::back ? s.back.func : s.front.func;
    if (value > CompareFunc::never || (face == Face::both && s.back.func > CompareFunc::never))
        return NX_MLN_BAD_ARGUMENT;
    if (face == Face::both && value != s.back.func) return NX_MLN_BAD_STATE;
    func = value;
    return NX_MLN_OK;
}
Status nvnDepthStencilStateSetStencilOp(DepthStencilState& s, Face face, StencilOp fail,
                                       StencilOp depthFail, StencilOp pass) noexcept {
    if (!validStencilFace(face) || !validOps(fail, depthFail, pass)) return NX_MLN_BAD_ARGUMENT;
    if (face != Face::back) s.front = {s.front.func, fail, depthFail, pass};
    if (face != Face::front) s.back = {s.back.func, fail, depthFail, pass};
    return NX_MLN_OK;
}
Status nvnDepthStencilStateGetStencilOp(const DepthStencilState& s, Face face, StencilOp& fail,
                                       StencilOp& depthFail, StencilOp& pass) noexcept {
    if (!validStencilFace(face)) return NX_MLN_BAD_ARGUMENT;
    const auto& value = face == Face::back ? s.back : s.front;
    if (!validStencil(value) || (face == Face::both && !validStencil(s.back)))
        return NX_MLN_BAD_ARGUMENT;
    if (face == Face::both && !sameOps(value, s.back)) return NX_MLN_BAD_STATE;
    fail = value.fail;
    depthFail = value.depthFail;
    pass = value.pass;
    return NX_MLN_OK;
}

Status nvnPolygonStateSetDefaults(PolygonState& state) noexcept {
    state = {};
    return NX_MLN_OK;
}
Status nvnPolygonStateSetCullFace(PolygonState& state, Face value) noexcept {
    if (!(value <= Face::both)) return NX_MLN_BAD_ARGUMENT;
    state.cull = value;
    return NX_MLN_OK;
}
Status nvnPolygonStateGetCullFace(const PolygonState& state, Face& out) noexcept {
    const auto value = state.cull;
    if (!(value <= Face::both)) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnPolygonStateSetFrontFace(PolygonState& state, FrontFace value) noexcept {
    if (!(value <= FrontFace::clockwise)) return NX_MLN_BAD_ARGUMENT;
    state.front = value;
    return NX_MLN_OK;
}
Status nvnPolygonStateGetFrontFace(const PolygonState& state, FrontFace& out) noexcept {
    const auto value = state.front;
    if (!(value <= FrontFace::clockwise)) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnPolygonStateSetPolygonMode(PolygonState& state, PolygonMode value) noexcept {
    if (!(value <= PolygonMode::point)) return NX_MLN_BAD_ARGUMENT;
    state.mode = value;
    return NX_MLN_OK;
}
Status nvnPolygonStateGetPolygonMode(const PolygonState& state, PolygonMode& out) noexcept {
    const auto value = state.mode;
    if (!(value <= PolygonMode::point)) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnPolygonStateSetPolygonOffsetEnables(PolygonState& state, std::uint32_t value) noexcept {
    if (!(value <= 7)) return NX_MLN_BAD_ARGUMENT;
    state.offsetMask = value;
    return NX_MLN_OK;
}
Status nvnPolygonStateGetPolygonOffsetEnables(const PolygonState& state, std::uint32_t& out) noexcept {
    const auto value = state.offsetMask;
    if (!(value <= 7)) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateSetDefaults(MultisampleState& state) noexcept {
    state = {};
    return NX_MLN_OK;
}
Status nvnMultisampleStateSetMultisampleEnable(MultisampleState& state, bool value) noexcept {
    state.enabled = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateGetMultisampleEnable(const MultisampleState& state, bool& out) noexcept {
    out = state.enabled;
    return NX_MLN_OK;
}
Status nvnMultisampleStateSetAlphaToCoverageEnable(MultisampleState& state, bool value) noexcept {
    state.alphaToCoverage = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateGetAlphaToCoverageEnable(const MultisampleState& state, bool& out) noexcept {
    out = state.alphaToCoverage;
    return NX_MLN_OK;
}
Status nvnMultisampleStateSetAlphaToCoverageDither(MultisampleState& state, bool value) noexcept {
    state.alphaToCoverageDither = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateGetAlphaToCoverageDither(const MultisampleState& state, bool& out) noexcept {
    out = state.alphaToCoverageDither;
    return NX_MLN_OK;
}
Status nvnMultisampleStateSetSamples(MultisampleState& state, std::uint32_t value) noexcept {
    if (!(validSamples(value))) return NX_MLN_BAD_ARGUMENT;
    state.samples = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateGetSamples(const MultisampleState& state, std::uint32_t& out) noexcept {
    const auto value = state.samples;
    if (!(validSamples(value))) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateSetRasterSamples(MultisampleState& state, std::uint32_t value) noexcept {
    if (!(validSamples(value))) return NX_MLN_BAD_ARGUMENT;
    state.rasterSamples = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateGetRasterSamples(const MultisampleState& state, std::uint32_t& out) noexcept {
    const auto value = state.rasterSamples;
    if (!(validSamples(value))) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateSetCoverageModulationMode(MultisampleState& state, CoverageModulation value) noexcept {
    if (!(value <= CoverageModulation::rgba)) return NX_MLN_BAD_ARGUMENT;
    state.modulation = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateGetCoverageModulationMode(const MultisampleState& state, CoverageModulation& out) noexcept {
    const auto value = state.modulation;
    if (!(value <= CoverageModulation::rgba)) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateSetCoverageToColorEnable(MultisampleState& state, bool value) noexcept {
    state.coverageToColor = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateGetCoverageToColorEnable(const MultisampleState& state, bool& out) noexcept {
    out = state.coverageToColor;
    return NX_MLN_OK;
}
Status nvnMultisampleStateSetCoverageToColorOutput(MultisampleState& state, std::uint32_t value) noexcept {
    if (!(value < colorTargetCount)) return NX_MLN_BAD_ARGUMENT;
    state.coverageOutput = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateGetCoverageToColorOutput(const MultisampleState& state, std::uint32_t& out) noexcept {
    const auto value = state.coverageOutput;
    if (!(value < colorTargetCount)) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateSetCoverageTruncationEnable(MultisampleState& state, bool value) noexcept {
    state.coverageTruncation = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateGetCoverageTruncationEnable(const MultisampleState& state, bool& out) noexcept {
    out = state.coverageTruncation;
    return NX_MLN_OK;
}
Status nvnMultisampleStateSetSampleLocationsEnable(MultisampleState& state, bool value) noexcept {
    state.locationsEnabled = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateGetSampleLocationsEnable(const MultisampleState& state, bool& out) noexcept {
    out = state.locationsEnabled;
    return NX_MLN_OK;
}
Status nvnMultisampleStateSetSampleLocationsGridEnable(MultisampleState& state, bool value) noexcept {
    state.gridEnabled = value;
    return NX_MLN_OK;
}
Status nvnMultisampleStateGetSampleLocationsGridEnable(const MultisampleState& state, bool& out) noexcept {
    out = state.gridEnabled;
    return NX_MLN_OK;
}
Status nvnMultisampleStateGetSampleLocationsGrid(const MultisampleState& s, std::uint32_t& width,
                                                 std::uint32_t& height) noexcept {
    if (!validSamples(s.rasterSamples)) return NX_MLN_BAD_ARGUMENT;
    // A host-side 16-entry table, tiled into near-square blocks. This does
    // not query GPU sample locations or claim support for a custom grid.
    const auto pixels = s.gridEnabled ? 16u / s.rasterSamples : 1u;
    width = pixels >= 8 ? 4u : (pixels >= 2 ? 2u : 1u);
    height = pixels / width;
    return NX_MLN_OK;
}
Status nvnMultisampleStateSetSampleLocations(MultisampleState& s, std::size_t first,
                                             std::size_t count, const SampleLocations& points) noexcept {
    if (!validRange(first, count)) return NX_MLN_BAD_ARGUMENT;
    auto next = s.locations;
    for (std::size_t i = 0; i < count; ++i) {
        if (!validLocation(points[i])) return NX_MLN_BAD_ARGUMENT;
        next[first + i] = points[i];
    }
    s.locations = next;
    return NX_MLN_OK;
}
Status nvnMultisampleStateGetSampleLocations(const MultisampleState& s, std::size_t first,
                                             std::size_t count, SampleLocations& points) noexcept {
    if (!validRange(first, count)) return NX_MLN_BAD_ARGUMENT;
    const auto saved = s.locations;
    for (std::size_t i = 0; i < count; ++i)
        if (!validLocation(saved[first + i])) return NX_MLN_BAD_ARGUMENT;
    for (std::size_t i = 0; i < count; ++i) points[i] = saved[first + i];
    return NX_MLN_OK;
}

Status nvnVertexAttribStateSetDefaults(VertexAttribState& state) noexcept {
    state = {};
    return NX_MLN_OK;
}
Status nvnVertexAttribStateSetStreamIndex(VertexAttribState& state, std::uint32_t value) noexcept {
    if (!(value < NX_MLN_VERTEX_SLOTS)) return NX_MLN_BAD_ARGUMENT;
    state.stream = value;
    return NX_MLN_OK;
}
Status nvnVertexAttribStateGetStreamIndex(const VertexAttribState& state, std::uint32_t& out) noexcept {
    const auto value = state.stream;
    if (!(value < NX_MLN_VERTEX_SLOTS)) return NX_MLN_BAD_ARGUMENT;
    out = value;
    return NX_MLN_OK;
}
Status nvnVertexAttribStateSetFormat(VertexAttribState& s, VertexFormat format, std::uint64_t offset) noexcept {
    if (!validFormat(format, offset)) return NX_MLN_BAD_ARGUMENT;
    s.format = format;
    s.offset = static_cast<std::uint32_t>(offset);
    return NX_MLN_OK;
}
Status nvnVertexAttribStateGetFormat(const VertexAttribState& s, VertexFormat& format,
                                     std::uint32_t& offset) noexcept {
    if (!validFormat(s.format, s.offset)) return NX_MLN_BAD_ARGUMENT;
    format = s.format;
    offset = s.offset;
    return NX_MLN_OK;
}

Status nvnVertexStreamStateSetDefaults(VertexStreamState& state) noexcept {
    state = {};
    return NX_MLN_OK;
}
Status nvnVertexStreamStateSetStride(VertexStreamState& s, std::uint64_t bytes) noexcept {
    if (bytes > UINT32_MAX) return NX_MLN_BAD_ARGUMENT;
    s.stride = static_cast<std::uint32_t>(bytes);
    return NX_MLN_OK;
}
Status nvnVertexStreamStateGetStride(const VertexStreamState& s, std::uint32_t& bytes) noexcept {
    bytes = s.stride;
    return NX_MLN_OK;
}
Status nvnVertexStreamStateSetDivisor(VertexStreamState& s, std::uint64_t divisor) noexcept {
    if (divisor > UINT32_MAX) return NX_MLN_BAD_ARGUMENT;
    s.divisor = static_cast<std::uint32_t>(divisor);
    return NX_MLN_OK;
}
Status nvnVertexStreamStateGetDivisor(const VertexStreamState& s, std::uint32_t& divisor) noexcept {
    divisor = s.divisor;
    return NX_MLN_OK;
}
namespace {
// Check the caller-owned fields that survive the merge. Draw-time tests for
// target dimensions, depth attachments and device capabilities stay native.
bool validDynamicState(const NxMlnRasterState& s) noexcept {
    if (s.topology > NX_MLN_TRIANGLE_FAN || s.depthClamp > 1 ||
        !std::isfinite(s.factor) || !std::isfinite(s.units) || !std::isfinite(s.clamp))
        return false;
    for (float value : s.blend) if (!std::isfinite(value)) return false;
    const auto& a = s.area;
    if (a.flags & ~15u) return false;
    if (a.flags & NX_MLN_VIEWPORT) {
        for (float value : a.viewport) if (!std::isfinite(value)) return false;
        if (a.viewport[2] <= 0 || a.viewport[3] <= 0 ||
            !std::isfinite(a.viewport[0] + a.viewport[2]) ||
            !std::isfinite(a.viewport[1] + a.viewport[3])) return false;
    }
    if ((a.flags & NX_MLN_DEPTH_RANGE) &&
        (!std::isfinite(a.depth[0]) || !std::isfinite(a.depth[1]))) return false;
    if ((a.flags & NX_MLN_SCISSOR) && (a.scissor[2] < 0 || a.scissor[3] < 0)) return false;
    return true;
}

Status checkRaster(const RasterBindings& binding) noexcept {
    const auto& b = binding.blend;
    const auto& c = binding.color;
    const auto& masks = binding.channelMask.disabled;
    const auto& d = binding.depthStencil;
    const auto& p = binding.polygon;
    const auto& m = binding.multisample;

    if (b.target >= colorTargetCount || !validFactors(b.srcColor, b.dstColor, b.srcAlpha, b.dstAlpha) ||
        !validEquations(b.rgb, b.alpha) || b.mode > AdvancedMode::luminosity ||
        b.overlap > AdvancedOverlap::conjoint || c.logic > LogicOp::set ||
        c.alphaTest > CompareFunc::never || d.depthFunc > CompareFunc::never ||
        !validStencil(d.front) || !validStencil(d.back) || p.cull > Face::both ||
        p.front > FrontFace::clockwise || p.mode > PolygonMode::point || p.offsetMask > 7 ||
        !validSamples(m.samples) || !validSamples(m.rasterSamples) ||
        m.modulation > CoverageModulation::rgba || m.coverageOutput >= colorTargetCount)
        return NX_MLN_BAD_ARGUMENT;
    for (const auto mask : masks) if (mask > 15) return NX_MLN_BAD_ARGUMENT;
    for (const auto& point : m.locations) if (!validLocation(point)) return NX_MLN_BAD_ARGUMENT;

    // Reject even dormant non-default options that have no target field.
    if (b.target != 0 || b.mode != AdvancedMode::disabled ||
        b.overlap != AdvancedOverlap::uncorrelated || !b.premultipliedSrc || !b.normalizedDst ||
        c.logic != LogicOp::copy || c.alphaTest != CompareFunc::always)
        return NX_MLN_UNSUPPORTED;
    for (std::size_t i = 1; i < colorTargetCount; ++i)
        if (c.blendEnabled[i] || masks[i]) return NX_MLN_UNSUPPORTED;
    if (d.stencilTest || !defaultStencil(d.front) || !defaultStencil(d.back) ||
        (!d.depthTest && d.depthWrite) || p.mode != PolygonMode::fill)
        return NX_MLN_UNSUPPORTED;
    if (m.enabled || m.samples != 1 || m.rasterSamples != 1 || m.alphaToCoverageDither ||
        m.modulation != CoverageModulation::none || m.coverageToColor || m.coverageOutput ||
        m.coverageTruncation || m.locationsEnabled || m.gridEnabled)
        return NX_MLN_UNSUPPORTED;
    for (const auto& point : m.locations)
        if (point.x != 0.5f || point.y != 0.5f) return NX_MLN_UNSUPPORTED;
    return NX_MLN_OK;
}
} // namespace

Status RasterBindings::apply(NxMlnRasterState& inOut) const noexcept {
    if (!validDynamicState(inOut)) return NX_MLN_BAD_ARGUMENT;
    const Status rc = checkRaster(*this);
    if (rc != NX_MLN_OK) return rc;

    NxMlnBlend attachment{};
    attachment.enabled = color.blendEnabled[0];
    attachment.masked = channelMask.disabled[0];
    attachment.srcColor = static_cast<NxMlnFactor>(blend.srcColor);
    attachment.dstColor = static_cast<NxMlnFactor>(blend.dstColor);
    attachment.srcAlpha = static_cast<NxMlnFactor>(blend.srcAlpha);
    attachment.dstAlpha = static_cast<NxMlnFactor>(blend.dstAlpha);
    attachment.rgb = static_cast<NxMlnEquation>(blend.rgb);
    attachment.alpha = static_cast<NxMlnEquation>(blend.alpha);
    attachment.depth = !depthStencil.depthTest ? NX_DEPTH_DISABLED
                     : depthStencil.depthWrite ? NX_DEPTH_READ_WRITE : NX_DEPTH_READ;
    attachment.compare = static_cast<NxMlnComparison>(depthStencil.depthFunc);

    inOut.attachments = attachment;
    inOut.cull = static_cast<std::uint32_t>(polygon.cull);
    inOut.clockwise = polygon.front == FrontFace::clockwise;
    inOut.offsetMask = polygon.offsetMask;
    inOut.alphaCoverage = multisample.alphaToCoverage;
    return NX_MLN_OK;
}

Status VertexBindings::apply(NxMlnVertexLayout& out) const noexcept {
    static_assert(NX_MLN_VERTEX_SLOTS <= 32, "vertex masks are 32-bit");
    NxMlnVertexLayout next{};
    for (std::size_t i = 0; i < attributes.size(); ++i) {
        const auto& attr = attributes[i];
        if (attr.stream >= streams.size() || !validFormat(attr.format, attr.offset))
            return NX_MLN_BAD_ARGUMENT;
        if (attr.format == VertexFormat::disabled) {
            if (attr.stream) return NX_MLN_BAD_STATE;
            continue;
        }
        const auto& step = streams[attr.stream];
        if (step.stride % vertexAlignment(attr.format)) return NX_MLN_UNSUPPORTED;
        next.attributes |= 1u << i;
        next.streams |= 1u << attr.stream;
        next.attribute[i] = {static_cast<std::uint32_t>(attr.format), attr.stream, attr.offset};
        next.step[attr.stream] = {step.stride, step.divisor};
    }
    for (std::size_t i = 0; i < streams.size(); ++i)
        if (!(next.streams & (1u << i)) && (streams[i].stride || streams[i].divisor))
            return NX_MLN_BAD_STATE;
    out = next;
    return NX_MLN_OK;
}

} // namespace nvn2maleoon::api
