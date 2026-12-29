# Texture and sampler descriptor pools

Use `<nvn2maleoon/descriptors.hpp>` to register validated texture views and immutable sampler settings. A source handle selects exact registrations. Resolving it produces a typed snapshot that the host can pass to its native resource owner. The host supplies memory layout, optional byte encoding, native object creation and synchronization. The module uses no platform handle bit fields or inferred descriptor sizes.

## Register and retain a pair

```cpp
#include <nvn2maleoon/descriptors.hpp>

using namespace nvn2maleoon::api;
using nvn2maleoon::Status;

Status registerPair(const Device& device, const TexturePool& textures, size_t imageSlot,
                    const Texture& texture, const TextureView& view,
                    const SamplerPool& samplers, size_t samplerSlot, const Sampler& sampler,
                    DescriptorSnapshot& pin) {
    if (pin) return NX_MLN_BAD_STATE;
    auto rc = nvnTexturePoolRegisterTexture(textures, imageSlot, texture, view);
    if (rc == NX_MLN_OK)
        rc = nvnSamplerPoolRegisterSampler(samplers, samplerSlot, sampler);
    DescriptorHandle key;
    if (rc == NX_MLN_OK)
        rc = nvnDeviceGetTextureHandle(device, textures, imageSlot, samplers, samplerSlot, key);
    if (rc == NX_MLN_OK) rc = resolveDescriptor(device, key, pin);
    return rc;
}
```

Each registration above is a separate operation. Failure later in the example leaves successful earlier registrations in place. `pin->texture`, `pin->view` and `pin->sampler->descriptor` supply the host with the selected resource and concrete sampler settings. The first selected mip has dimensions `width`, `height` and `depth`. `viewOffset` is measured from the start of the texture, independently of the table's memory offset.

The host can upload the selected plane with `nvnTextureReadTexels` and create a native sampler from the pinned settings. Assign the resulting native view and sampler only after the target renderer confirms compatibility. Keep the snapshot and any native resource leases alongside the recording through the final completed submission. Timeout retains the same snapshot and ticket. Once all consumers finish, reset the snapshot.

## Reserve table storage

1. Create a mapped memory pool for the device. Keep its bytes and any cache callback context valid.
2. Choose a layout for each table. Pass `DescriptorTableLayout{slots, stride, payload, alignment}` to `nvnTexturePoolInitialize` or `nvnSamplerPoolInitialize` along with the pool and starting byte offset.
3. All four fields must be positive. Slots are counted in entries. The other fields are byte counts. Each stride must cover the payload. The mapped base address, offset and stride must satisfy the requested alignment. The entire reservation, including the final slot's padding, occupies `slots * stride` bytes. Size queries return the slot count.
4. Keep the underlying data disjoint. Within a linked copy of this module, overlapping mapped table ranges are rejected, including aliases through different memory pool handles. A table may not overlap the full backing range of a registered texture or retained texture snapshot. Texture views may overlap each other. The host must prevent aliases through different virtual mappings, other libraries and unrelated external resources.

Allocation and registration do not write to mapped storage. Table initialization reserves a checked range. Only populated entries allocate registration objects. The table retains the memory pool. Registration retains the texture or sampler. Registering a sampler builder first creates a validated sampler, so later changes to the builder have no effect.

## Handle kinds

| Device operation | Host interpretation |
| --- | --- |
| `nvnDeviceGetTextureHandle` | One sampled texture and one sampler belonging to the device. A reference comparison sampler requires D32. |
| `nvnDeviceGetSeparateTextureHandle` | One sampled texture and a resolved view. |
| `nvnDeviceGetSeparateSamplerHandle` | One immutable sampler. |
| `nvnDeviceGetTexelFetchHandle` | One sampled texture for integer coordinates. `readDescriptorTexel` reads a single texel from the selected view with no filtering. |
| `nvnDeviceGetImageHandle` | One image registered with explicit read or write access. `readDescriptorImage` and `writeDescriptorImage` enforce that selection for host transfers. |

Sampled textures and storage images share the same texture table. Storage images require one mip, the identity channel order and a view in R8, RG8 or RGBA8. A read-only texture allows only read-only image access. The texture API validates view bounds, format compatibility and channel order. Image reads and writes use coordinates relative to that view, including array layers. Native format support and descriptor binding capabilities must be checked by the host.

## Replacement and lifetime

Every successful registration gives that slot a new identity, even for identical values. Replacing either side invalidates a combined handle. A failed registration leaves the previous binding intact. Finalization invalidates remaining handles. Recreating the same slot or using the same address cannot revive an old key.

Pass an empty `DescriptorSnapshot` to `resolveDescriptor`. A snapshot stores the resource references and view values independently of the slot. It stays valid after replacement and pool finalization. Texel data remains live and may change under host synchronization. A snapshot does not retain mutable table bytes. Replacing a registration does not automatically export a new byte representation.

The host serializes operations on each pool. A pool with another owning reference cannot be finalized. Registration, finalization and nested exports against the same pool return busy during an export. Release all dependent snapshots before finalizing their underlying resources.

## Optional host byte export

Use `nvnTexturePoolWriteDescriptorTableData` or `nvnSamplerPoolWriteDescriptorTableData` only when a host has specified an encoding. Supply a first slot, a positive count and a `DescriptorEncoder`. Its nonthrowing callback receives each absolute slot index, a validated single-slot binding and exactly `payload` bytes of zeroed staging space. Treat the destination as unaligned bytes. Consume callback arguments synchronously.

The entire range is checked before encoding. Missing slots, missing callbacks or a callback failure leave mapped bytes untouched. Once every encoding succeeds, the module copies the payloads and flushes the affected ranges, preserving padding. A cache failure can leave updated CPU bytes and incomplete publication. Complete cache maintenance before allowing a consumer to use those bytes. The host must wait for readers of the mapped table before another export or reuse.

The typed lookup path never decodes arbitrary table bytes. Tests use a small application-defined summary format as a callback example. Native GPU descriptor encoding, automatic hardware submission and shader sampling are outside this module.
