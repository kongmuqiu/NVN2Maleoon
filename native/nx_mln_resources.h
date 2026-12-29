#pragma once
// Strict native Mln upload API used internally by the renderer.
#include "nx_mln_adapter.h"
#ifndef MLN_NO_PROTOTYPES
#define MLN_NO_PROTOTYPES 1
#endif
#include <maleoon/maleoon.h>
#include <cstddef>
#include <cstdint>

struct NxResident;
struct NxUpload;
struct NxResidentSource {
    MlnImageDescriptor image{};
    MlnImageViewDescriptor view{};
    const MlnBufferImageCopyRegion* copies{};
    uint32_t count{};
    const uint8_t* bytes{};
    size_t length{};
    bool storage{};
    bool writable{};
};
// The caller keeps r alive until every resource and upload is released.
// The transfer, destination and its command graph survive a wait timeout.
NxMlnStatus nx_mln_upload_image(NxMlnRenderer* r,const NxResidentSource& source,NxUpload** pending,
                                 NxResident** result,uint64_t timeout);
NxMlnStatus nx_mln_finish_upload(NxUpload** pending,NxResident** result,uint64_t timeout);
// No queue submission or layout transition. The first consumer must
// transition from UNDEFINED and replace the complete colour image.
NxMlnStatus nx_mln_create_blit_target(NxMlnRenderer*,const NxResidentSource&,NxResident** result);
// Opt-in, one-level movie target. Uses the same input as create_blit_target.
// The normal view remains RGBA8 UNORM. Sample only through the sRGB view
// after a completed transfer and an explicit shader-read transition.
// No upload, layout change or fallback occurs here. Failure leaves *out null.
NxMlnStatus nx_mln_create_sampleable_blit(NxMlnRenderer*,const NxResidentSource&,
                                          MlnFormat sampleFmt,NxResident** out);
MlnResourceView nx_mln_sampled_blit_view(const NxResident* image);
NxMlnStatus nx_mln_resident_buffer(NxMlnRenderer* r,const void* src,size_t size,NxResident** result);
MlnResourceView nx_mln_resident_view(const NxResident* image);
MlnResource nx_mln_resident_handle(const NxResident* image);
// Valid only inside the renderer's post-timeline storage callback.
NxMlnStatus nx_mln_resident_readback(NxResident*,size_t size,const uint8_t** data);
void nx_mln_destroy_resident(NxResident* image);
NxMlnStatus nx_mln_image_features(NxMlnRenderer*,MlnGpuFeatures* features,MlnGpuLimits* limits);
NxMlnStatus nx_mln_format_features(NxMlnRenderer*,MlnFormat,MlnFormatFeatureFlags*);
