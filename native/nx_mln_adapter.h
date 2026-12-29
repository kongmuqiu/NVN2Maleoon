#ifndef NX_MLN_ADAPTER_H
#define NX_MLN_ADAPTER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Matches the public Maleoon header handles and calling convention on OHOS.
 * The C interface need not include the C++ standard headers of the SDK. */
typedef struct MlnDevice_T* NxMlnDevice;
typedef struct MlnQueue_T* NxMlnQueue;
typedef void (*NxMlnProc)(void);
typedef NxMlnProc (*NxMlnGetDeviceProcAddr)(NxMlnDevice device, const char* name);
typedef struct NxMlnRenderer NxMlnRenderer;
typedef uint64_t NxMlnId;

typedef enum NxMlnStatus {
    NX_MLN_OK = 0, NX_MLN_TIMEOUT = 1, NX_MLN_BUSY = 2,
    NX_MLN_BAD_ARGUMENT = -1, NX_MLN_BAD_STATE = -2, NX_MLN_MISSING_API = -3,
    NX_MLN_NO_MEMORY = -4, NX_MLN_DRIVER_ERROR = -5, NX_MLN_DEVICE_LOST = -6,
    NX_MLN_UNSUPPORTED = -7, NX_MLN_PIXEL_MISMATCH = -8,
    /* A GPU signal was observed, but the result could not be published.
     * The ticket is terminal. Retrying it must never report success. */
    NX_MLN_WRITEBACK_FAILED = -9
} NxMlnStatus;
typedef struct NxMlnConfig {
    NxMlnDevice device;
    NxMlnQueue queue;
    NxMlnGetDeviceProcAddr getDeviceProcAddr;
    uint32_t width, height;
} NxMlnConfig;

/* A layout belongs to one renderer. Slots refer to shader locations, and
 * offsets and stride are bytes in a single interleaved vertex stream. */
typedef enum NxMlnFormat {
    NX_MLN_FLOAT2=1, NX_MLN_FLOAT3, NX_MLN_FLOAT4, NX_MLN_RGBA8_UNORM, NX_MLN_HALF2
} NxMlnFormat;
typedef struct NxMlnAttribute {
    uint32_t location, offset;
    NxMlnFormat format;
} NxMlnAttribute;
typedef struct NxMlnLayout {
    uint32_t stride, count;
    NxMlnAttribute attributes[16];
    uint32_t uniformBytes; /* optional set 0 binding 0 for vertex and fragment */
    uint32_t depth;        /* D32, clear to one and compare less */
} NxMlnLayout;
typedef struct MlnResource_T* NxMlnImage;

typedef enum NxMlnBufferKind {
    NX_MLN_VERTEX = 1, NX_MLN_INDEX16 = 2, NX_MLN_INDEX32 = 3,
    /* Offsets and sizes remain source bytes. Each element is widened
     * exactly once at upload to the driver's native unsigned 16-bit type. */
    NX_MLN_INDEX8 = 4
} NxMlnBufferKind;
typedef struct NxMlnVertex {
    float x, y;
    float r, g, b, a;
} NxMlnVertex;
typedef struct NxMlnProgramDesc {
    const uint32_t* vertex;
    size_t vertexBytes;
    const uint32_t* fragment;
    size_t fragmentBytes;
} NxMlnProgramDesc;
typedef struct NxMlnDraw {
    NxMlnId program, vertexBuffer, indexBuffer; /* zero indexBuffer = non-indexed */
    uint64_t vertexOffset, indexOffset; /* byte offsets */
    uint32_t first, count; /* vertices or indices */
    uint32_t instanceCount, firstInstance;
    int32_t baseVertex; /* indexed draws only */
} NxMlnDraw;

/* Single recording owner, one in-flight frame. Device and queue stay borrowed.
 * The caller must serialize access to the queue with other submitters.
 * Never release the device before close succeeds. */
NxMlnStatus nx_mln_open(const NxMlnConfig* config, NxMlnRenderer** renderer);
NxMlnStatus nx_mln_open_ex(const NxMlnConfig*, const NxMlnLayout*, NxMlnRenderer**);
NxMlnStatus nx_mln_uniform(NxMlnRenderer*, size_t offset, const void* src, size_t bytes);
/* Returns a borrowed completed color target in TRANSFER_SRC_OPTIMAL. It
 * remains valid until the next begin or close. Finish presenting before then. */
NxMlnStatus nx_mln_completed_image(NxMlnRenderer*, uint64_t ticket, NxMlnImage* image);
NxMlnStatus nx_mln_resident_sample(const NxMlnRenderer*,uint64_t ticket,uint32_t* lit,uint32_t* contrast);
/* Explicit test-only download of the completed window target while it is
 * still in TRANSFER_SRC. Returns scalar statistics only. */
NxMlnStatus nx_mln_present_sample(NxMlnRenderer*,uint64_t ticket,uint64_t serial,uint32_t* lit,uint32_t* contrast);
NxMlnStatus nx_mln_close(NxMlnRenderer** renderer);
NxMlnStatus nx_mln_program(NxMlnRenderer*, const NxMlnProgramDesc*, NxMlnId* id);
NxMlnStatus nx_mln_buffer(NxMlnRenderer*, NxMlnBufferKind kind, size_t bytes, NxMlnId* id);
NxMlnStatus nx_mln_upload(NxMlnRenderer*, NxMlnId buffer, size_t offset, const void* data, size_t bytes);
NxMlnStatus nx_mln_release(NxMlnRenderer*, NxMlnId id);
/* Resize while idle. Preserves resource IDs, layout, queue and uniform
 * contents. A successful size change retires the previous completed image. */
NxMlnStatus nx_mln_resize(NxMlnRenderer*, uint32_t width, uint32_t height);
enum { NX_MLN_BEGIN_CLEAR_COLOR = 1u, NX_MLN_BEGIN_GLOBAL_BARRIER = 2u };
NxMlnStatus nx_mln_begin_flags(NxMlnRenderer*, const float clearRgba[4], uint32_t flags);
NxMlnStatus nx_mln_begin(NxMlnRenderer*, const float clearRgba[4]);
NxMlnStatus nx_mln_draw(NxMlnRenderer*, const NxMlnDraw* draw);
/* Append a full memory dependency after the preceding draw or explicit
 * clear. Subsequent draws reload the attachments without clearing them. */
NxMlnStatus nx_mln_graphics_barrier(NxMlnRenderer*);
NxMlnStatus nx_mln_cancel(NxMlnRenderer*);
NxMlnStatus nx_mln_commit(NxMlnRenderer*, uint64_t* ticket);
NxMlnStatus nx_mln_wait(NxMlnRenderer*, uint64_t ticket, uint64_t timeoutNs);
/* Only the last completed frame remains readable, until the next begin. */
NxMlnStatus nx_mln_read_rgba8(NxMlnRenderer*, uint64_t ticket, void* dst, size_t capacity, size_t rowPitch);

typedef struct NxMlnCheck {
    uint32_t frames, pixels, mismatches, guardErrors;
    uint32_t step;
    uint64_t ticket;
    /* Only set when a submitted frame is still pending. Keep the borrowed
     * device alive and call nx_mln_finish_check() before destroying it. */
    NxMlnRenderer* pending;
} NxMlnCheck;

/* Two real queue submissions. All geometry and SPIR-V are self-contained.
 * Pass a fresh output record. No resources are borrowed from an application. */
NxMlnStatus nx_mln_verify(NxMlnDevice device, NxMlnQueue queue,
                          NxMlnGetDeviceProcAddr getDeviceProcAddr, NxMlnCheck* check);
NxMlnStatus nx_mln_finish_check(NxMlnCheck* check, uint64_t timeoutNs);

#ifdef __cplusplus
}
#endif
#endif
