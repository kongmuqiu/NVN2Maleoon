# Host graphics state

`<nvn2maleoon/state.hpp>` exposes C++17 value types in `nvn2maleoon::api`.
Link `src/state.cpp` with the host library. These names identify source functions.
Their signatures, numeric codes, defaults and array sizes are host conventions.
No external ABI, binary state layout or SDK header is required.

## Recording raster state

```cpp
#include <nvn2maleoon/state.hpp>

nvn2maleoon::Status recordAlphaBlend(nvn2maleoon::CommandBuffer& commands,
                                     NxMlnRasterState& raster) {
    using namespace nvn2maleoon::api;
    RasterBindings state{};
    auto rc = nvnColorStateSetBlendEnable(state.color, 0, true);
    if (rc != NX_MLN_OK) return rc;
    rc = nvnBlendStateSetBlendFunc(state.blend,
        BlendFactor::srcAlpha, BlendFactor::invSrcAlpha,
        BlendFactor::one, BlendFactor::invSrcAlpha);
    if (rc != NX_MLN_OK) return rc;
    rc = state.apply(raster);
    if (rc != NX_MLN_OK) return rc;
    return commands.setRasterState(raster);
}
```

Call this during an open recording. Each draw records a copy. Start with
`NxMlnRasterState raster{}` or reuse a valid raster value. A successful
`apply` replaces the six groups below together and preserves topology,
depth clamp, depth bias values, blend constants and area. Depth testing
requires a depth attachment at draw time. The host defaults explicitly
disable depth testing and writing instead of inheriting the program setting.

| State | Default | Values mapped by the current renderer |
|---|---|---|
| BlendState | Target 0, one/zero factors, add | Fourteen factors and five equations, RGB and alpha separately |
| ColorState | Blending off, copy, always | Blend enable for target 0 |
| ChannelMaskState | All channels writable | Target 0, true means writable. Native disabled bits are R=1, G=2, B=4, A=8 |
| DepthStencilState | Tests and writes off, depth comparison less | Disabled, read or read/write, with eight comparisons |
| PolygonState | No cull, counterclockwise, fill, no bias | Four cull modes, winding and bias enable bits point=1, line=2, fill=4 |
| MultisampleState | One sample and raster sample, all features off | Alpha-to-coverage flag only. This flag does not change sample count |

The host can stage and query additional settings. Applying a non-default
setting without a native representation returns `NX_MLN_UNSUPPORTED`,
even when another switch would make it dormant. This covers targets 1–7,
advanced blending, logic operations, alpha tests, stencil configuration,
depth writes without a depth test, point or line polygon modes, multisampling,
dithering, custom sample locations and coverage controls other than the flag above.
Use `SetDefaults` on the relevant group to remove its pending options.

For stencil setters `Face::both` writes both faces. A query of both faces
returns `NX_MLN_BAD_STATE` if the requested values differ. `Face::none`
is valid only for culling.

Sample counts are 1, 2, 4, 8 or 16. The sample table holds 16 points in
[0, 1) on each axis, initially (0.5, 0.5). A nonempty range copies between
the table at `first` and the start of the caller's array. The grid query
describes host table storage. It returns 1×1 with the grid off. With the
grid on, raster counts 1, 2, 4, 8 and 16 map to 4×4, 4×2, 2×2, 2×1 and
1×1 respectively. It does not report a hardware sampling pattern.

## Vertex layouts

```cpp
#include <nvn2maleoon/state.hpp>

nvn2maleoon::Status makePositions(NxMlnVertexLayout& layout) {
    using namespace nvn2maleoon::api;
    VertexBindings state{};
    auto rc = nvnVertexAttribStateSetFormat(state.attributes[0], VertexFormat::float3, 0);
    if (rc != NX_MLN_OK) return rc;
    rc = nvnVertexStreamStateSetStride(state.streams[0], 12);
    if (rc != NX_MLN_OK) return rc;
    return state.apply(layout);
}
```

Pass the resulting layout to `nx_mln_program_vertices` or
`nx_mln_draw_vertices` with appropriate resource ranges. The host
`CommandBuffer::setRasterState` accepts only raster state.
The 16 locations and streams can be sparse. Only enabled attributes and
their referenced streams enter the two native bit masks. Formats start
disabled. A disabled attribute must have offset and stream zero. An
unreferenced stream must retain zero stride and divisor. Zero stride on a
referenced stream selects one constant element. Divisor zero steps per
vertex. Positive values step per instance group.

Attribute offsets and strides are byte counts. Float2/3/4 require alignment
4, half2 requires 2 and RGBA8 UNORM requires 1. The native renderer checks
the device's format support, limits, resource ranges and any draw-specific
restrictions, including nonzero first instance with a divisor above one.

## Validation and tests

Setters validate before mutation. Getters return values through distinct
output references. A failed getter or conversion preserves its output.
Malformed inputs return `NX_MLN_BAD_ARGUMENT`. Inconsistent bindings return
`NX_MLN_BAD_STATE`. An unrepresentable configuration or unsupported stride
alignment returns `NX_MLN_UNSUPPORTED`. State operations allocate no resources.

The standalone test uses runtime checks that remain active with `NDEBUG`.
Run the following from the source tree using an existing build directory.

```sh
c++ -std=c++17 -Iinclude -Inative src/state.cpp tests/state.cpp -o build/state-test
build/state-test
build/state-test --list
```

The last command runs the same assertions and lists each distinct public
function whose call returned success. It exits on the first failed assertion.

| Test group | Distinct public calls |
|---|---:|
| BlendState | 15 |
| ColorState | 7 |
| ChannelMaskState | 3 |
| DepthStencilState | 13 |
| PolygonState | 9 |
| MultisampleState | 26 |
| VertexAttribState | 5 |
| VertexStreamState | 5 |
| Total | 83 |
