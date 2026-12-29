# Host-linear textures and views

The C++17 interface in `<nvn2maleoon/texture.hpp>` works on a host-owned memory pool. The public function names identify operations. The structures, signatures, enum values and byte layout are defined by this library. A host supplies decoded dimensions, format and mapped storage.

## Example

This example selects the second layer of the second mip of a two-layer texture. The pool needs at least 96 bytes from offset zero. The base level occupies 64 bytes and the second level occupies 16 bytes. The sample uses the remaining 16 bytes as a prefix. Both the device and the pool must already be initialized.

```cpp
#include <nvn2maleoon/texture.hpp>
#include <array>

using namespace nvn2maleoon::api;
using nvn2maleoon::Status;

Status writeLayer(const Device& device, const MemoryPool& pool, Texture& output) {
    TextureBuilder b;
    TextureView v;
    auto rc = nvnTextureBuilderSetDevice(b, device);
    if (rc == NX_MLN_OK) rc = nvnTextureBuilderSetTarget(b, TextureTarget::TwoDArray);
    if (rc == NX_MLN_OK) rc = nvnTextureBuilderSetSize3D(b, 4, 2, 2);
    if (rc == NX_MLN_OK) rc = nvnTextureBuilderSetFormat(b, TextureFormat::RGBA8);
    if (rc == NX_MLN_OK) rc = nvnTextureBuilderSetLevels(b, 2);
    if (rc == NX_MLN_OK) rc = nvnTextureBuilderSetStorage(b, pool, 16);
    if (rc == NX_MLN_OK) rc = nvnTextureViewSetLevels(v, 1, 1);
    if (rc == NX_MLN_OK) rc = nvnTextureViewSetLayers(v, 1, 1);
    if (rc == NX_MLN_OK) rc = nvnTextureViewSetTarget(v, TextureTarget::TwoD);
    if (rc == NX_MLN_OK) rc = nvnTextureInitialize(output, b);
    if (rc != NX_MLN_OK) return rc;
    const std::array<uint8_t,8> pixels{255,0,0,255, 0,255,0,255};
    const TextureRegion row{0,0,0,2,1,1,0};
    return nvnTextureWriteTexels(output, v, row, pixels.data(), pixels.size());
}
```

The selected row starts at pool byte 88. Its texture-relative view offset is 72. Pass a null handle as `output`. Once initialization succeeds, the caller owns the texture even if a later cache flush fails. Call `nvnTextureFinalize` after the last consumer releases its reference.

## Layout contract

| Setting | Rules |
| --- | --- |
| Default descriptor | TwoD, RGBA8, one sample, one mip, linear, identity channels, automatic base row pitch. Set a positive width before requesting the storage size. |
| OneD | Height and depth are one. |
| TwoD | Depth is one. |
| TwoDArray | Depth is the layer count and stays fixed across all levels. |
| ThreeD | Depth is the slice count and shrinks at each mip. |
| Texel size | R8 uses one byte, RG8 uses two, RGBA8, RGBA8Srgb and D32 use four. D32 preserves the four raw bytes of each depth value. |
| Alignment | The pool offset and explicit base row pitch must be multiples of the texel size. |
| Stride | Builder stride zero selects a tight row. An initialized texture reports the effective base row pitch. Lower levels always use tight rows. |
| Access | LinearReadOnly rejects texture write operations. The host still controls access to the underlying memory mapping. |

The size setters set dimensions and reset unused dimensions to one. Choose the target separately. Each mip contains all of its slices, with rows contiguous inside each slice including the declared padding. Each following spatial dimension is half the preceding one, rounded down and clamped to one. The chain ends at the first all-unit spatial extent. The layout includes the final row's full storage pitch. For a level with row pitch P, height H and depth D, its total size is P × H × D.

Use `nvnTextureBuilderGetStorageAlignment` and `nvnTextureBuilderGetStorageSize` when allocating a pool subrange. Validation of the final shape occurs when computing the layout and again at initialization. Every byte span must fit in `ptrdiff_t` and the mapped region. The texture address holds a pool reference, an offset and the exact chain size.

## Views and transfers

- A default view inherits the target, format and channel order and selects all levels and layers. Setters take a zero-based first index and a positive count. Getters report the original selection, including zero counts for inherited ranges. Views are values that can be reused with compatible textures.
- Each transfer uses `TextureRegion{x, y, z, width, height, depth, level}`. Coordinates are in texels relative to the view. For a TwoDArray, z addresses a selected layer. A single array layer may be viewed as TwoD. For a ThreeD texture, select slices through z and depth in that mip. Layer selection is reserved for array layers.
- The first selected layer of the first selected level defines `nvnTextureGetViewOffset` and `nvnTextureBuilderGetViewOffset`. Both results are relative to the beginning of the texture. Add the pool offset only when addressing the pool itself.
- RGBA8 and RGBA8Srgb views can share the same encoded bytes. There is no gamma conversion. A reversible four-channel permutation specifies which physical byte each logical channel reads. Writes apply the inverse. View permutations replace the texture setting. Other formats require the identity permutation.
- Pitches and host capacity are bytes. For strided transfers, a zero row pitch selects the visible row width in bytes. A zero slice pitch selects row pitch times the visible height. The supplied capacity must reach the end of the final addressed texel. The copy preserves every gap in both layouts. The host span and the entire bound texture must be disjoint.
- A texture comparison checks the pool, offset and resolved layout including access flags. Labels and debug IDs are independent. View comparisons compare the specified fields, so an inherited value and an explicit override are distinguishable.

## Cache and lifetime

For ExplicitCache pools the copy functions invalidate before a host read and flush after a host write. The callbacks receive pool-relative ranges. Adjacent complete rows or slices can share a call. Partial rows avoid unrelated bytes and padding. A failed invalidation leaves the destination untouched. A failed flush leaves the newly written CPU bytes in place and can be retried with `nvnTextureFlushTexels`. Direct pool users can call `nvnTextureInvalidateTexels` and `nvnTextureFlushTexels` for a selected region. Coherent pools need no callback.

The host serializes access, waits for GPU producers before CPU access, and preserves the mapped memory and cache callback context. Builders hold weak references. Textures keep the pool alive, and the pool keeps its device alive. A copied texture handle keeps finalization busy. An exported address retains the pool independently. A plain view carries no ownership.

The `InitialPlane` example in `tests/texture.cpp` implements the existing `NxMlnTargetSource` callback. It checks a host-selected format token and target extent, retains a texture and performs a tightly packed read of the selected plane. The callback test requires no driver. Real integration must match the native byte format supplied by the renderer.

## Limits

The module supports single-plane, single-sample, uncompressed linear data. It rejects invalid dimensions, overflow, insufficient capacity, cross-device binding and unsupported views. Multisampling, tiling, packed external layouts, sparse storage, stencil extraction, external graphics objects and native GPU allocation are outside its scope. Cache maintenance alone provides no GPU submission or completion guarantee.
