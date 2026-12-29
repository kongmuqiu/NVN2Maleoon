// SPDX-License-Identifier: MIT
#pragma once

#include <nvn2maleoon/commands.hpp>
#include "nx_mln_vertices.h"
#include <array>
#include <cstddef>
#include <cstdint>

// Source-level host values. These are not binary layouts or guest enum codes.
// Construction and SetDefaults produce identical states. Setters validate before
// writing. apply() checks the complete record, including direct field edits.
namespace nvn2maleoon::api {

inline constexpr std::size_t colorTargetCount = 8;
inline constexpr std::size_t sampleLocationCount = 16;

enum class BlendFactor : std::uint32_t {
    zero = NX_FACTOR_ZERO, one = NX_FACTOR_ONE,
    srcAlpha = NX_FACTOR_SRC_ALPHA, invSrcAlpha = NX_FACTOR_INV_SRC_ALPHA,
    dstAlpha = NX_FACTOR_DST_ALPHA, invDstAlpha = NX_FACTOR_INV_DST_ALPHA,
    srcColor = NX_FACTOR_SRC_COLOR, invSrcColor = NX_FACTOR_INV_SRC_COLOR,
    dstColor = NX_FACTOR_DST_COLOR, invDstColor = NX_FACTOR_INV_DST_COLOR,
    constantColor = NX_FACTOR_CONSTANT_COLOR, invConstantColor = NX_FACTOR_INV_CONSTANT_COLOR,
    constantAlpha = NX_FACTOR_CONSTANT_ALPHA, invConstantAlpha = NX_FACTOR_INV_CONSTANT_ALPHA
};
enum class BlendEquation : std::uint32_t {
    add = NX_BLEND_ADD, minimum = NX_BLEND_MIN, maximum = NX_BLEND_MAX,
    subtract = NX_BLEND_SUB, reverseSubtract = NX_BLEND_REVERSE_SUB
};
enum class CompareFunc : std::uint32_t {
    less = NX_TEST_LESS, lessEqual = NX_TEST_LEQUAL, greater = NX_TEST_GREATER,
    greaterEqual = NX_TEST_GEQUAL, equal = NX_TEST_EQUAL, notEqual = NX_TEST_NOT_EQUAL,
    always = NX_TEST_ALWAYS, never = NX_TEST_NEVER
};
enum class AdvancedMode : std::uint32_t {
    disabled, multiply, screen, overlay, darken, lighten, colorDodge, colorBurn,
    hardLight, softLight, difference, exclusion, hue, saturation, color, luminosity
};
enum class AdvancedOverlap : std::uint32_t { uncorrelated, disjoint, conjoint };
enum class LogicOp : std::uint32_t {
    copy, clear, andOp, andReverse, andInverted, noOp, xorOp, orOp, nor,
    equivalent, invert, orReverse, copyInverted, orInverted, nand, set
};
enum class Face : std::uint32_t { none, front, back, both };
enum class FrontFace : std::uint32_t { counterClockwise, clockwise };
enum class PolygonMode : std::uint32_t { fill, line, point };
enum class StencilOp : std::uint32_t {
    keep, zero, replace, incrementClamp, decrementClamp, invert, incrementWrap, decrementWrap
};
enum class CoverageModulation : std::uint32_t { none, rgb, alpha, rgba };
enum class VertexFormat : std::uint32_t {
    disabled = 0, float2 = NX_MLN_FLOAT2, float3 = NX_MLN_FLOAT3, float4 = NX_MLN_FLOAT4,
    rgba8Unorm = NX_MLN_RGBA8_UNORM, half2 = NX_MLN_HALF2
};

struct BlendState {
    std::uint32_t target{};
    BlendFactor srcColor{BlendFactor::one}, dstColor{BlendFactor::zero};
    BlendFactor srcAlpha{BlendFactor::one}, dstAlpha{BlendFactor::zero};
    BlendEquation rgb{BlendEquation::add}, alpha{BlendEquation::add};
    AdvancedMode mode{AdvancedMode::disabled};
    AdvancedOverlap overlap{AdvancedOverlap::uncorrelated};
    bool premultipliedSrc{true}, normalizedDst{true};
};

Status nvnBlendStateSetDefaults(BlendState&) noexcept;
Status nvnBlendStateSetBlendTarget(BlendState&, std::uint32_t target) noexcept;
Status nvnBlendStateSetBlendFunc(BlendState&, BlendFactor srcColor, BlendFactor dstColor,
                                BlendFactor srcAlpha, BlendFactor dstAlpha) noexcept;
Status nvnBlendStateSetBlendEquation(BlendState&, BlendEquation rgb, BlendEquation alpha) noexcept;
Status nvnBlendStateSetAdvancedMode(BlendState&, AdvancedMode) noexcept;
Status nvnBlendStateSetAdvancedOverlap(BlendState&, AdvancedOverlap) noexcept;
Status nvnBlendStateSetAdvancedPremultipliedSrc(BlendState&, bool) noexcept;
Status nvnBlendStateSetAdvancedNormalizedDst(BlendState&, bool) noexcept;
Status nvnBlendStateGetBlendTarget(const BlendState&, std::uint32_t& target) noexcept;
Status nvnBlendStateGetBlendFunc(const BlendState&, BlendFactor& srcColor, BlendFactor& dstColor,
                                BlendFactor& srcAlpha, BlendFactor& dstAlpha) noexcept;
Status nvnBlendStateGetBlendEquation(const BlendState&, BlendEquation& rgb, BlendEquation& alpha) noexcept;
Status nvnBlendStateGetAdvancedMode(const BlendState&, AdvancedMode&) noexcept;
Status nvnBlendStateGetAdvancedOverlap(const BlendState&, AdvancedOverlap&) noexcept;
Status nvnBlendStateGetAdvancedPremultipliedSrc(const BlendState&, bool&) noexcept;
Status nvnBlendStateGetAdvancedNormalizedDst(const BlendState&, bool&) noexcept;

struct ColorState {
    std::array<bool, colorTargetCount> blendEnabled{};
    LogicOp logic{LogicOp::copy};
    CompareFunc alphaTest{CompareFunc::always};
};

Status nvnColorStateSetDefaults(ColorState&) noexcept;
Status nvnColorStateSetBlendEnable(ColorState&, std::uint32_t target, bool enabled) noexcept;
Status nvnColorStateSetLogicOp(ColorState&, LogicOp) noexcept;
Status nvnColorStateSetAlphaTest(ColorState&, CompareFunc) noexcept;
Status nvnColorStateGetBlendEnable(const ColorState&, std::uint32_t target, bool& enabled) noexcept;
Status nvnColorStateGetLogicOp(const ColorState&, LogicOp&) noexcept;
Status nvnColorStateGetAlphaTest(const ColorState&, CompareFunc&) noexcept;

struct ChannelMaskState {
    // Bits mark disabled channels, matching NxMlnBlend::masked.
    std::array<std::uint32_t, colorTargetCount> disabled{};
};

Status nvnChannelMaskStateSetDefaults(ChannelMaskState&) noexcept;
Status nvnChannelMaskStateSetChannelMask(ChannelMaskState&, std::uint32_t target,
                                         bool r, bool g, bool b, bool a) noexcept;
Status nvnChannelMaskStateGetChannelMask(const ChannelMaskState&, std::uint32_t target,
                                         bool& r, bool& g, bool& b, bool& a) noexcept;

struct StencilFaceState {
    CompareFunc func{CompareFunc::always};
    StencilOp fail{StencilOp::keep}, depthFail{StencilOp::keep}, pass{StencilOp::keep};
};
struct DepthStencilState {
    bool depthTest{}, depthWrite{}, stencilTest{};
    CompareFunc depthFunc{CompareFunc::less};
    StencilFaceState front{}, back{};
};

Status nvnDepthStencilStateSetDefaults(DepthStencilState&) noexcept;
Status nvnDepthStencilStateSetDepthTestEnable(DepthStencilState&, bool) noexcept;
Status nvnDepthStencilStateSetDepthWriteEnable(DepthStencilState&, bool) noexcept;
Status nvnDepthStencilStateSetDepthFunc(DepthStencilState&, CompareFunc) noexcept;
Status nvnDepthStencilStateSetStencilTestEnable(DepthStencilState&, bool) noexcept;
Status nvnDepthStencilStateSetStencilFunc(DepthStencilState&, Face, CompareFunc) noexcept;
Status nvnDepthStencilStateSetStencilOp(DepthStencilState&, Face, StencilOp fail,
                                       StencilOp depthFail, StencilOp pass) noexcept;
Status nvnDepthStencilStateGetDepthTestEnable(const DepthStencilState&, bool&) noexcept;
Status nvnDepthStencilStateGetDepthWriteEnable(const DepthStencilState&, bool&) noexcept;
Status nvnDepthStencilStateGetDepthFunc(const DepthStencilState&, CompareFunc&) noexcept;
Status nvnDepthStencilStateGetStencilTestEnable(const DepthStencilState&, bool&) noexcept;
Status nvnDepthStencilStateGetStencilFunc(const DepthStencilState&, Face, CompareFunc&) noexcept;
Status nvnDepthStencilStateGetStencilOp(const DepthStencilState&, Face, StencilOp& fail,
                                       StencilOp& depthFail, StencilOp& pass) noexcept;

struct PolygonState {
    Face cull{Face::none};
    FrontFace front{FrontFace::counterClockwise};
    PolygonMode mode{PolygonMode::fill};
    std::uint32_t offsetMask{}; // point = 1, line = 2, fill = 4
};

Status nvnPolygonStateSetDefaults(PolygonState&) noexcept;
Status nvnPolygonStateSetCullFace(PolygonState&, Face) noexcept;
Status nvnPolygonStateSetFrontFace(PolygonState&, FrontFace) noexcept;
Status nvnPolygonStateSetPolygonMode(PolygonState&, PolygonMode) noexcept;
Status nvnPolygonStateSetPolygonOffsetEnables(PolygonState&, std::uint32_t mask) noexcept;
Status nvnPolygonStateGetCullFace(const PolygonState&, Face&) noexcept;
Status nvnPolygonStateGetFrontFace(const PolygonState&, FrontFace&) noexcept;
Status nvnPolygonStateGetPolygonMode(const PolygonState&, PolygonMode&) noexcept;
Status nvnPolygonStateGetPolygonOffsetEnables(const PolygonState&, std::uint32_t& mask) noexcept;

struct SampleLocation { float x{0.5f}, y{0.5f}; };
using SampleLocations = std::array<SampleLocation, sampleLocationCount>;
struct MultisampleState {
    bool enabled{}, alphaToCoverage{}, alphaToCoverageDither{};
    std::uint32_t samples{1}, rasterSamples{1};
    CoverageModulation modulation{CoverageModulation::none};
    bool coverageToColor{}, coverageTruncation{};
    std::uint32_t coverageOutput{};
    bool locationsEnabled{}, gridEnabled{};
    SampleLocations locations{};
};

Status nvnMultisampleStateSetDefaults(MultisampleState&) noexcept;
Status nvnMultisampleStateSetMultisampleEnable(MultisampleState&, bool) noexcept;
Status nvnMultisampleStateSetSamples(MultisampleState&, std::uint32_t) noexcept;
Status nvnMultisampleStateSetAlphaToCoverageEnable(MultisampleState&, bool) noexcept;
Status nvnMultisampleStateSetAlphaToCoverageDither(MultisampleState&, bool) noexcept;
Status nvnMultisampleStateSetRasterSamples(MultisampleState&, std::uint32_t) noexcept;
Status nvnMultisampleStateSetCoverageModulationMode(MultisampleState&, CoverageModulation) noexcept;
Status nvnMultisampleStateSetCoverageToColorEnable(MultisampleState&, bool) noexcept;
Status nvnMultisampleStateSetCoverageToColorOutput(MultisampleState&, std::uint32_t target) noexcept;
Status nvnMultisampleStateSetCoverageTruncationEnable(MultisampleState&, bool) noexcept;
Status nvnMultisampleStateSetSampleLocationsEnable(MultisampleState&, bool) noexcept;
Status nvnMultisampleStateSetSampleLocationsGridEnable(MultisampleState&, bool) noexcept;
// Copy the first count entries of the host array to [first, first + count).
Status nvnMultisampleStateSetSampleLocations(MultisampleState&, std::size_t first,
                                             std::size_t count, const SampleLocations&) noexcept;
Status nvnMultisampleStateGetMultisampleEnable(const MultisampleState&, bool&) noexcept;
Status nvnMultisampleStateGetSamples(const MultisampleState&, std::uint32_t&) noexcept;
Status nvnMultisampleStateGetAlphaToCoverageEnable(const MultisampleState&, bool&) noexcept;
Status nvnMultisampleStateGetAlphaToCoverageDither(const MultisampleState&, bool&) noexcept;
Status nvnMultisampleStateGetRasterSamples(const MultisampleState&, std::uint32_t&) noexcept;
Status nvnMultisampleStateGetCoverageModulationMode(const MultisampleState&, CoverageModulation&) noexcept;
Status nvnMultisampleStateGetCoverageToColorEnable(const MultisampleState&, bool&) noexcept;
Status nvnMultisampleStateGetCoverageToColorOutput(const MultisampleState&, std::uint32_t& target) noexcept;
Status nvnMultisampleStateGetCoverageTruncationEnable(const MultisampleState&, bool&) noexcept;
Status nvnMultisampleStateGetSampleLocationsEnable(const MultisampleState&, bool&) noexcept;
Status nvnMultisampleStateGetSampleLocationsGridEnable(const MultisampleState&, bool&) noexcept;
Status nvnMultisampleStateGetSampleLocationsGrid(const MultisampleState&, std::uint32_t& width,
                                                 std::uint32_t& height) noexcept;
// Read the selected range into the first count entries. The tail is preserved.
Status nvnMultisampleStateGetSampleLocations(const MultisampleState&, std::size_t first,
                                             std::size_t count, SampleLocations&) noexcept;

struct VertexAttribState {
    VertexFormat format{VertexFormat::disabled};
    std::uint32_t offset{}, stream{};
};
struct VertexStreamState {
    std::uint32_t stride{}, divisor{};
};

Status nvnVertexAttribStateSetDefaults(VertexAttribState&) noexcept;
Status nvnVertexAttribStateSetFormat(VertexAttribState&, VertexFormat, std::uint64_t offset) noexcept;
Status nvnVertexAttribStateSetStreamIndex(VertexAttribState&, std::uint32_t stream) noexcept;
Status nvnVertexAttribStateGetFormat(const VertexAttribState&, VertexFormat&, std::uint32_t& offset) noexcept;
Status nvnVertexAttribStateGetStreamIndex(const VertexAttribState&, std::uint32_t& stream) noexcept;
Status nvnVertexStreamStateSetDefaults(VertexStreamState&) noexcept;
Status nvnVertexStreamStateSetStride(VertexStreamState&, std::uint64_t bytes) noexcept;
Status nvnVertexStreamStateSetDivisor(VertexStreamState&, std::uint64_t divisor) noexcept;
Status nvnVertexStreamStateGetStride(const VertexStreamState&, std::uint32_t& bytes) noexcept;
Status nvnVertexStreamStateGetDivisor(const VertexStreamState&, std::uint32_t& divisor) noexcept;

struct RasterBindings {
    BlendState blend{};
    ColorState color{};
    ChannelMaskState channelMask{};
    DepthStencilState depthStencil{};
    PolygonState polygon{};
    MultisampleState multisample{};

    // Preserve the host's area, topology, depth clamp, blend constants and bias.
    // Unsupported state leaves inOut unchanged.
    Status apply(NxMlnRasterState& inOut) const noexcept;
};

struct VertexBindings {
    std::array<VertexAttribState, NX_MLN_VERTEX_SLOTS> attributes{};
    std::array<VertexStreamState, NX_MLN_VERTEX_SLOTS> streams{};

    // Build a complete layout for nx_mln_program_vertices / nx_mln_draw_vertices.
    Status apply(NxMlnVertexLayout& out) const noexcept;
};

} // namespace nvn2maleoon::api
